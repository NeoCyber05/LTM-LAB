#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Bộ tự chấm IT4062 - Bài tập tuần 10: TCP server dùng poll() (I/O multiplexing).

    python3 grade.py --zip HotenSV_MSSV_HW10.zip
    python3 grade.py --dir thu_muc_bai_lam [--only S2,S3]

QUY TẮC CỔNG (GATE): server PHẢI dùng poll().
  G1  Mã nguồn server (*.c trừ client.c) có gọi poll(  -> không có thì TỔNG ĐIỂM = 0
Chỉ in lưu ý (không trừ điểm):
  G2  Mã nguồn server có gọi fork/vfork/clone/pthread_create/select/pselect/ppoll/epoll_*
  G3  Khi phục vụ nhiều client, server có nhiều hơn 1 luồng hoặc có tiến trình con

Chỉ dùng thư viện chuẩn của Python. Bộ chấm không sửa bài làm (chạy trên bản sao).
"""
import argparse
import hashlib
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import zipfile

TEN_MB = 10 * 1024 * 1024
FILE_TEST_SIZE = 10_000_000          # M4: kích thước file không phải trọng tâm, 10 MB thập phân là đủ
ERROR_RE = re.compile(r"(error|lỗi|\bloi\b|invalid|không hợp lệ|khong hop le)", re.IGNORECASE)


class Fail(Exception):
    pass


# ---------------------------------------------------------------------------
# Tiện ích dữ liệu
# ---------------------------------------------------------------------------
def md5u(data):
    return hashlib.md5(data).hexdigest().upper()


def split_md5(data):
    h = md5u(data)
    return "".join(c for c in h if c.isalpha()), "".join(c for c in h if c.isdigit())


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def rand_bytes(n):
    return os.urandom(n)


def text_bytes(n, seed=0):
    """n byte văn bản ASCII in được (có xuống dòng), khác nhau theo seed."""
    line = (f"seed{seed:04d} " + "".join(chr(33 + (seed * 7 + k) % 94) for k in range(60)) + "\n").encode()
    out = (line * (n // len(line) + 1))[:n]
    return out[:-1] + b"\n" if n else out


# ---------------------------------------------------------------------------
# Cổng multiplexing
# ---------------------------------------------------------------------------
# Chú thích, chuỗi và hằng ký tự được nhận diện trong CÙNG MỘT lượt quét, nên '"' hay
# "http://..." hay "/*" trong chuỗi không làm lệch phần còn lại của mã nguồn.
_C_TOKEN = re.compile(r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'""", re.S)


def strip_c_comments(src):
    def repl(m):
        t = m.group(0)
        if t.startswith("//"):
            return " "
        if t.startswith("/*"):
            return " " + "\n" * t.count("\n")
        return t[0] * 2                                    # "" hoặc '' (bỏ nội dung)
    src = re.sub(r"\\\n", "", src)                         # nối dòng bằng '\'
    return _C_TOKEN.sub(repl, src)


FORBIDDEN = ["fork", "vfork", "clone", "pthread_create", "select", "pselect", "ppoll",
             "epoll_create", "epoll_create1", "epoll_wait", "epoll_pwait", "thrd_create"]
CLIENT_FILES = {"client.c"}            # client không bị xét (được dùng select() để chờ bàn phím + socket)
_FUNC_DEF = re.compile(r"\b(\w+)\s*\([^;{}()]*\)\s*\{")


def static_gate(root):
    """Trả (ok, [vi phạm], [lưu ý]). Quét các file .c của server (mọi .c trừ client.c).
    Vi phạm DUY NHẤT: không gọi poll(). Các lời gọi fork/pthread/select... chỉ được in lưu ý."""
    msgs, warns, found_poll = [], [], False
    for dirpath, _, files in os.walk(root):
        for fn in sorted(files):
            if not fn.endswith(".c"):
                continue
            path = os.path.join(dirpath, fn)
            with open(path, encoding="utf-8", errors="replace") as f:
                code = strip_c_comments(f.read())
            is_client = fn.lower() in CLIENT_FILES
            if not is_client and re.search(r"(?<![\w.>])poll\s*\(", code):
                found_poll = True
            own = set(_FUNC_DEF.findall(code))            # hàm do sinh viên tự định nghĩa
            for name in FORBIDDEN:
                if name in own:
                    continue
                if re.search(rf"(?<![\w.>]){name}\s*\(", code) and not is_client:
                    warns.append(f"{fn}: có gọi {name}() (không trừ điểm; GV có thể xem lại)")
    if not found_poll:
        msgs.insert(0, "không tìm thấy lời gọi poll() trong mã nguồn server")
    return (not msgs), msgs, warns


def proc_threads(pid):
    try:
        with open(f"/proc/{pid}/status") as f:
            for line in f:
                if line.startswith("Threads:"):
                    return int(line.split()[1])
    except OSError:
        pass
    return None


def proc_children(pid):
    kids = []
    for d in os.listdir("/proc"):
        if not d.isdigit():
            continue
        try:
            with open(f"/proc/{d}/status") as f:
                for line in f:
                    if line.startswith("PPid:") and int(line.split()[1]) == pid:
                        kids.append(int(d))
                        break
        except OSError:
            pass
    return kids


# ---------------------------------------------------------------------------
# Server / client
# ---------------------------------------------------------------------------
class Server:
    def __init__(self, bindir, run_dir):
        self.port = free_port()
        self.run_dir = run_dir
        self.log_path = os.path.join(run_dir, f"server_{self.port}.log")
        self.logf = open(self.log_path, "wb")
        self.proc = subprocess.Popen([os.path.join(bindir, "server"), str(self.port)],
                                     cwd=run_dir, stdout=self.logf, stderr=subprocess.STDOUT,
                                     start_new_session=True)
        deadline = time.time() + 3
        while True:
            if self.proc.poll() is not None:
                raise Fail(f"./server thoát ngay khi khởi động (mã {self.proc.returncode})")
            try:
                socket.create_connection(("127.0.0.1", self.port), timeout=0.3).close()
                break
            except OSError:
                if time.time() > deadline:
                    raise Fail("server không lắng nghe được trên cổng sau 3 giây")
                time.sleep(0.05)
        time.sleep(0.1)

    def alive(self):
        return self.proc.poll() is None

    def log(self, settle=0.4):
        time.sleep(settle)
        self.logf.flush()
        with open(self.log_path, "rb") as f:
            return f.read().decode("utf-8", errors="replace")

    def stop(self):
        try:
            os.killpg(self.proc.pid, signal.SIGKILL)
        except Exception:
            pass
        try:
            self.proc.wait(timeout=1)
        except Exception:
            pass
        self.logf.close()


class Raw:
    """Client thô nói giao thức HW10 để điều khiển chính xác từng byte."""

    def __init__(self, port):
        try:
            self.s = socket.create_connection(("127.0.0.1", port), timeout=10)
        except OSError as e:
            raise Fail(f"không kết nối được tới server (server bị chặn hoặc đã chết?): {e}")
        self.buf = b""

    def send(self, data):
        self.s.sendall(data)

    def line(self, timeout=5):
        self.s.settimeout(timeout)
        while b"\n" not in self.buf:
            try:
                chunk = self.s.recv(4096)
            except socket.timeout:
                raise Fail(f"quá {timeout}s mà server chưa trả lời")
            if not chunk:
                raise Fail("server đã đóng kết nối khi đang chờ phản hồi")
            self.buf += chunk
        ln, self.buf = self.buf.split(b"\n", 1)
        return ln.decode("utf-8", "replace").rstrip("\r")

    def closed(self, timeout=3):
        """True nếu server đóng kết nối (EOF) trong thời gian cho phép."""
        self.s.settimeout(timeout)
        try:
            while True:
                if self.s.recv(4096) == b"":
                    return True
        except socket.timeout:
            return False
        except OSError:
            return True

    def ask_str(self, text):
        b = text.encode()
        self.send(f"STR {len(b)}\n".encode() + b)
        first = self.line()
        if first.startswith("Error"):
            return first, None
        return first, self.line()

    def ask_file(self, name, data):
        self.send(f"FILE {len(data)} {name}\n".encode() + data)
        return self.line(timeout=15)

    def abort(self):
        import struct
        try:
            self.s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        except OSError:
            pass
        self.s.close()

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass


def run_client(bindir, run_dir, port, input_str, timeout=10):
    p = subprocess.Popen([os.path.join(bindir, "client"), "127.0.0.1", str(port)], cwd=run_dir,
                         stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True)
    try:
        out, _ = p.communicate(input=input_str, timeout=timeout)
        return p.returncode, out
    except subprocess.TimeoutExpired:
        p.kill()
        p.communicate()
        raise Fail(f"client không thoát sau {timeout}s (client phải thoát khi stdin đóng)")


class Ctx:
    def __init__(self, bindir):
        self.bindir = bindir
        self.dir = tempfile.mkdtemp(prefix="hw10_run_")
        self.servers = []
        self.raws = []

    def server(self):
        s = Server(self.bindir, self.dir)
        self.servers.append(s)
        return s

    def raw(self, srv):
        r = Raw(srv.port)
        self.raws.append(r)
        return r

    def client(self, srv, text, timeout=10):
        return run_client(self.bindir, self.dir, srv.port, text, timeout)

    def write(self, name, data):
        p = os.path.join(self.dir, name)
        with open(p, "wb") as f:
            f.write(data)
        return p

    def close(self):
        for r in self.raws:
            r.close()
        for s in self.servers:
            s.stop()
        shutil.rmtree(self.dir, ignore_errors=True)


def parallel(fn, items, timeout=60):
    items = list(items)
    out, errs = [None] * len(items), []

    def run(i, x):
        try:
            out[i] = fn(i, x)
        except Exception as e:  # noqa: BLE001
            errs.append(e)

    ths = [threading.Thread(target=run, args=(i, x), daemon=True) for i, x in enumerate(items)]
    for t in ths:
        t.start()
    deadline = time.time() + timeout
    for t in ths:
        t.join(max(0.0, deadline - time.time()))
    if errs:
        raise errs[0]
    if any(t.is_alive() for t in ths):
        raise Fail(f"một số client chưa xong sau {timeout}s (server bị chặn?)")
    return out


# ---------------------------------------------------------------------------
# Test
# ---------------------------------------------------------------------------
TESTS = []


def test(tid, pts, title):
    def deco(fn):
        TESTS.append((tid, pts, title, fn))
        return fn
    return deco


@test("C2", 0.50, "Tham số: server không tham số/cổng sai; client thiếu tham số/IP sai/cổng đóng → thoát mã ≠ 0")
def t_args(cx):
    def rc(args):
        try:
            return subprocess.run(args, capture_output=True, timeout=5, stdin=subprocess.DEVNULL).returncode
        except subprocess.TimeoutExpired:
            raise Fail(f"`{' '.join(os.path.basename(a) for a in args[:1])} ...` bị treo")
    s, c = os.path.join(cx.bindir, "server"), os.path.join(cx.bindir, "client")
    for args, what in [([s], "server không tham số"), ([s, "99999"], "server cổng 99999"),
                       ([s, "abc"], "server cổng abc"), ([c], "client không tham số"),
                       ([c, "127.0.0.1"], "client thiếu cổng"),
                       ([c, "999.999.999.999", "5500"], "client IP sai"),
                       ([c, "127.0.0.1", str(free_port())], "client tới cổng đóng")]:
        if rc(args) == 0:
            raise Fail(f"{what}: phải thoát với mã khác 0")


@test("M1", 1.00, "Chế độ 1: MD5 in hoa tách chữ/số, hiển thị ở cả server và client")
def t_m1(cx):
    words = ["hust", "1a2b3cd", "123", "abcd", "IT4062"]
    srv = cx.server()
    rc, out = cx.client(srv, "1\n" + "\n".join(words) + "\n\n")
    log = srv.log()
    if rc != 0:
        raise Fail(f"client phải thoát mã 0 khi hết stdin (nhận {rc})")
    for w in words:
        le, di = split_md5(w.encode())
        for where, text in (("log server", log), ("output client", out)):
            if le not in text or di not in text:
                raise Fail(f"{where} thiếu xâu chữ '{le}' hoặc xâu số '{di}' của MD5('{w}')")
    if ERROR_RE.search(out):
        raise Fail("client nhận lỗi với xâu hợp lệ")


@test("M2", 0.50, "Chế độ 1: xâu có ký tự đặc biệt/dấu cách → báo lỗi, không tính MD5, phiên vẫn chạy")
def t_m2(cx):
    srv = cx.server()
    rc, out = cx.client(srv, "1\nAb15CD$\nhello world\nabc\n\n")
    log = srv.log()
    errs = [l for l in out.splitlines() if ERROR_RE.search(l)]
    if len(errs) < 2:
        raise Fail(f"cần ≥ 2 thông báo lỗi ở client, nhận {len(errs)}")
    for bad in (b"Ab15CD$", b"hello world"):
        if md5u(bad) in log or split_md5(bad)[0] in log:
            raise Fail(f"server không được tính MD5 cho xâu không hợp lệ {bad.decode()!r}")
    le, di = split_md5(b"abc")
    if le not in log or di not in log:
        raise Fail("xâu hợp lệ 'abc' sau lỗi không được xử lý")


@test("M3", 1.50, "Chế độ 2: gửi file văn bản → server lưu file, hiển thị nội dung; client nhận đúng MD5 in hoa")
def t_m3(cx):
    content = ("HW10 IT4062 - TCP poll()\nUNIQUE_TOKEN_7f3a9c\nNetwork programming\n"
               "0123456789 abcdefghij\n").encode()
    path = cx.write("hw10_text.txt", content)
    srv = cx.server()
    rc, out = cx.client(srv, f"1\nhust\n\n2\n{path}\n")
    log = srv.log()
    if split_md5(b"hust")[0] not in log:
        raise Fail("chuyển từ chế độ 1 sang chế độ 2 trong cùng phiên bị lỗi")
    if md5u(content) not in out:
        raise Fail(f"client không nhận MD5 in hoa đúng {md5u(content)}")
    for tok in ("UNIQUE_TOKEN_7f3a9c", "0123456789 abcdefghij"):
        if tok not in log:
            raise Fail(f"log server thiếu nội dung file ('{tok}')")
    d = os.path.join(cx.dir, "received_files")
    saved = [f for f in (os.listdir(d) if os.path.isdir(d) else []) if f.endswith("hw10_text.txt")]
    if not saved:
        raise Fail("không thấy file đã lưu trong received_files/")
    with open(os.path.join(d, saved[0]), "rb") as f:
        if f.read() != content:
            raise Fail("nội dung file đã lưu khác file gốc")


@test("M4", 1.00, "Chế độ 2: gửi được file văn bản 10 MB (10 000 000 byte), MD5 khớp")
def t_m4(cx):
    data = text_bytes(FILE_TEST_SIZE, seed=10)
    path = cx.write("ten_mb.txt", data)
    srv = cx.server()
    rc, out = cx.client(srv, f"2\n{path}\n", timeout=60)
    if md5u(data) not in out:
        hint = ""
        if ERROR_RE.search(out):
            hint = " – file bị từ chối; giới hạn kích thước phải cho phép ít nhất 10 000 000 byte"
        raise Fail("client không nhận đúng MD5 của file 10 MB (file 10 MB phải gửi được)" + hint)


@test("S1", 1.00, "30 client đồng thời (xâu + file xen kẽ): tất cả nhận đúng, file lưu đủ và đúng nội dung")
def t_s1(cx):
    srv = cx.server()
    n = 30
    payloads = [text_bytes(5000 + 3000 * i, seed=i) for i in range(n)]

    def worker(i, _):
        r = cx.raw(srv)
        for k in range(5):
            word = f"user{i}word{k}"
            le, di = r.ask_str(word)
            exp = split_md5(word.encode())
            if (le, di) != exp:
                raise Fail(f"client {i}: phản hồi cho '{word}' sai: {le!r},{di!r} (mong đợi {exp})")
            if k == 2:
                got = r.ask_file(f"f{i}.bin", payloads[i])
                if got != md5u(payloads[i]):
                    raise Fail(f"client {i}: MD5 file sai: {got}")
        return True

    parallel(worker, range(n))
    d = os.path.join(cx.dir, "received_files")
    files = os.listdir(d) if os.path.isdir(d) else []
    for i in range(n):
        m = [f for f in files if f.endswith(f"_f{i}.bin")]
        if len(m) != 1:
            raise Fail(f"phải có đúng 1 file lưu cho client {i}, thấy {len(m)}")
        with open(os.path.join(d, m[0]), "rb") as f:
            if f.read() != payloads[i]:
                raise Fail(f"file của client {i} lưu sai nội dung (dữ liệu bị trộn giữa các client?)")


@test("S2", 1.00, "Client A gửi dở header (không có '\\n') rồi im lặng → client B vẫn được phục vụ ngay")
def t_s2(cx):
    srv = cx.server()
    a = cx.raw(srv)
    a.send(b"STR 1")                       # header dở dang, chưa có xuống dòng
    time.sleep(0.3)
    b = cx.raw(srv)
    t0 = time.time()
    le, di = b.ask_str("hello123")
    if (le, di) != split_md5(b"hello123"):
        raise Fail("client B nhận kết quả sai")
    if time.time() - t0 > 2:
        raise Fail("client B bị chậm: server bị chặn bởi client A")
    a.send(b"0\n0123456789")               # A hoàn tất: STR 10 + 10 byte
    ra = a.line(), a.line()
    if ra != split_md5(b"0123456789"):
        raise Fail(f"client A sau khi hoàn tất header phải nhận kết quả đúng, nhận {ra}")


@test("S3", 1.00, "Client A gửi file dở giữa chừng rồi treo → B,C vẫn được phục vụ; A hoàn tất sau vẫn đúng")
def t_s3(cx):
    srv = cx.server()
    data = text_bytes(300000, seed=77)
    a = cx.raw(srv)
    a.send(f"FILE {len(data)} slow.bin\n".encode() + data[:100000])
    time.sleep(0.4)
    for i in range(3):
        c = cx.raw(srv)
        le, di = c.ask_str(f"other{i}")
        if (le, di) != split_md5(f"other{i}".encode()):
            raise Fail(f"client khác nhận sai khi A đang gửi dở file ({i})")
        other = text_bytes(2000, seed=100 + i)
        got = c.ask_file(f"o{i}.bin", other)
        if got != md5u(other):
            raise Fail(f"client khác nhận MD5 sai khi A đang gửi dở: {got!r}")
    a.send(data[100000:])
    got = a.line(timeout=10)
    if got != md5u(data):
        raise Fail("client A hoàn tất file sau khi bị treo: MD5 sai")


@test("S4", 0.50, "Nhiều client gửi từng byte một xen kẽ nhau → mỗi client nhận đúng kết quả của mình")
def t_s4(cx):
    srv = cx.server()
    words = ["alpha1", "beta22", "gamma333", "delta4444"]
    rs = [cx.raw(srv) for _ in words]
    msgs = [f"STR {len(w)}\n{w}".encode() for w in words]
    for pos in range(max(len(m) for m in msgs)):
        for r, m in zip(rs, msgs):
            if pos < len(m):
                r.send(m[pos:pos + 1])
        time.sleep(0.003)
    for r, w in zip(rs, words):
        got = (r.line(), r.line())
        if got != split_md5(w.encode()):
            raise Fail(f"client '{w}' nhận {got}, mong đợi {split_md5(w.encode())}")


@test("S5", 0.50, "Client ngắt đột ngột (giữa header, giữa file, RST) hoặc không đọc phản hồi → server sống, client khác vẫn được phục vụ")
def t_s5(cx):
    srv = cx.server()
    # Client "tham lam": dồn rất nhiều yêu cầu nhưng không bao giờ đọc phản hồi.
    # Server gửi kiểu chặn sẽ đứng ở send(); server đúng thì đệm/ngắt client này.
    gs = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    gs.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)   # đầy nhanh => server gặp EAGAIN
    gs.connect(("127.0.0.1", srv.port))
    greedy = Raw.__new__(Raw)
    greedy.s, greedy.buf = gs, b""
    cx.raws.append(greedy)
    flood = b"STR 1\na" * 60000                         # ~2 MB phản hồi nếu trả hết

    def pump():
        gs.settimeout(8)
        try:
            gs.sendall(flood)
        except OSError:
            pass
    th = threading.Thread(target=pump, daemon=True)
    th.start()
    time.sleep(1.0)
    probe = cx.raw(srv)
    t0 = time.time()
    if probe.ask_str("notblocked1") != split_md5(b"notblocked1") or time.time() - t0 > 2:
        raise Fail("một client không đọc phản hồi đã làm server bị chặn")

    a = cx.raw(srv)
    a.send(b"STR 50\nabc")
    a.abort()
    b = cx.raw(srv)
    b.send(b"FILE 100000 half.bin\n" + rand_bytes(5000))
    b.close()
    c = cx.raw(srv)
    c.send(b"FIL")
    c.abort()
    for i in range(5):
        r = cx.raw(srv)
        r.send(b"STR 3\nabc")
        r.close()
    time.sleep(0.3)
    if not srv.alive():
        raise Fail("server đã thoát sau khi client ngắt kết nối đột ngột")
    ok = cx.raw(srv)
    if ok.ask_str("afterchaos") != split_md5(b"afterchaos"):
        raise Fail("server không phục vụ đúng sau khi client ngắt đột ngột")
    if "Client disconnected" not in srv.log():
        raise Fail("server phải in 'Client disconnected.' khi client rời đi")


@test("S6", 0.50, "200 kết nối cùng lúc giữ mở, rồi tất cả cùng gửi → server vẫn đáp ứng đủ")
def t_s6(cx):
    srv = cx.server()
    n = 200
    rs = []
    for _ in range(n):
        rs.append(cx.raw(srv))
    for i, r in enumerate(rs):
        r.send(f"STR {len(str(i))}\n{i}".encode())
    for i, r in enumerate(rs):
        got = (r.line(timeout=10), r.line(timeout=10))
        if got != split_md5(str(i).encode()):
            raise Fail(f"kết nối {i}/{n} nhận sai kết quả")


@test("S7", 0.50, "Giao thức: nhiều yêu cầu gộp trong 1 lần gửi; dòng trống; lệnh lạ/header sai/quá dài → Error và đóng; STR 0 → Error, giữ kết nối")
def t_s7(cx):
    srv = cx.server()
    r = cx.raw(srv)
    r.send(b"STR 3\nabcSTR 4\ntest\nSTR 2\nZ9")      # 3 yêu cầu dính nhau
    for w in ("abc", "test", "Z9"):
        got = (r.line(), r.line())
        if got != split_md5(w.encode()):
            raise Fail(f"yêu cầu gộp: '{w}' nhận {got}")
    r.send(b"\n\r\n")                                  # dòng trống phải được bỏ qua
    if r.ask_str("after") != split_md5(b"after"):
        raise Fail("sau dòng trống server phải phục vụ tiếp")
    long_hdr = b"STR " + b"1" * 2000 + b"\n"          # header > 1023 byte
    for bad in (b"HELLO 1\nx\n", b"STR abc\n", b"STR -5\n", b"FILE x y\n", long_hdr):
        rb = cx.raw(srv)
        rb.send(bad)
        what = "header quá dài" if bad is long_hdr else f"header sai {bad!r}"
        if not rb.line().startswith("Error"):
            raise Fail(f"{what} phải trả 'Error...'")
        if not rb.closed():
            raise Fail(f"sau {what} server phải đóng kết nối đó")
    rb = cx.raw(srv)
    rb.send(b"STR 0\n")                                # chuỗi rỗng: lỗi, không treo
    if not rb.line().startswith("Error"):
        raise Fail("xâu rỗng phải bị báo lỗi (không phải chữ/số)")
    if rb.ask_str("keep1") != split_md5(b"keep1"):
        raise Fail("sau 'STR 0' server phải giữ kết nối và phục vụ tiếp")
    if not srv.alive():
        raise Fail("server thoát khi gặp yêu cầu sai")


def dynamic_gate(cx):
    """G3: nhiều client cùng kết nối, server vẫn 1 luồng và 0 tiến trình con."""
    srv = cx.server()
    try:                                   # thăm dò thất bại không ảnh hưởng việc đo G3
        rs = [cx.raw(srv) for _ in range(20)]
        for r in rs[:5]:
            r.ask_str("probe1")
    except Fail:
        pass
    time.sleep(0.4)
    th = proc_threads(srv.proc.pid)
    kids = proc_children(srv.proc.pid)
    problems = []
    if th is not None and th != 1:
        problems.append(f"khi chạy, server có {th} luồng (không trừ điểm)")
    if kids:
        problems.append(f"khi chạy, server có {len(kids)} tiến trình con (không trừ điểm)")
    return (not problems), problems


# ---------------------------------------------------------------------------
# Điều phối
# ---------------------------------------------------------------------------
def find_makefile_dir(root):
    for dirpath, dirnames, filenames in os.walk(root):
        depth = dirpath[len(root):].count(os.sep)
        if "Makefile" in filenames or "makefile" in filenames:
            return dirpath
        if depth >= 1:
            dirnames[:] = []
    return None


def build(mk):
    for n in ("server", "client"):
        p = os.path.join(mk, n)
        if os.path.exists(p):
            os.remove(p)
    try:
        r = subprocess.run(["make"], cwd=mk, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
    except subprocess.TimeoutExpired:
        return False, "make chạy quá 120 giây"
    out = r.stdout.decode("utf-8", "replace")
    miss = [n for n in ("server", "client") if not os.access(os.path.join(mk, n), os.X_OK)]
    if r.returncode != 0 or miss:
        return False, out + (f"\nKhông tạo được: {', '.join(miss)}" if miss else "")
    return True, out


def run_one(bindir, fn):
    cx = Ctx(bindir)
    try:
        try:
            fn(cx)
            return True, ""
        except Fail as e:
            msg = str(e)
        except Exception as e:  # noqa: BLE001
            msg = f"lỗi không mong đợi: {type(e).__name__}: {e}"
        for s in cx.servers[-1:]:
            tail = s.log(0.1).splitlines()[-6:]
            if tail:
                msg += "\n      [log server]\n" + "\n".join("      | " + x[:150] for x in tail)
        return False, msg
    finally:
        cx.close()


def main():
    ap = argparse.ArgumentParser(description="Bộ tự chấm IT4062 HW10 (poll)")
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--zip", metavar="FILE.zip")
    g.add_argument("--dir", metavar="THU_MUC")
    ap.add_argument("--only", default="", help="chỉ chạy các test này, ví dụ S2,S3")
    args = ap.parse_args()
    wanted = {x.strip().upper() for x in args.only.split(",") if x.strip()}

    for tool in ("make", "gcc"):
        if not shutil.which(tool):
            print(f"Thiếu công cụ '{tool}'.")
            sys.exit(2)
    if args.zip and not re.match(r"^.+_\d{6,12}_HW10\.zip$", os.path.basename(args.zip)):
        print("[!] Tên file nộp nên có dạng HotenSV_MSSV_HW10.zip (ví dụ NguyenVanA_20161234_HW10.zip).")

    work = tempfile.mkdtemp(prefix="hw10_src_")
    try:
        root = os.path.join(work, "src")
        if args.zip:
            with zipfile.ZipFile(args.zip) as z:
                z.extractall(root)
        else:
            shutil.copytree(args.dir, root)
        mk = find_makefile_dir(root)
        print("=" * 70)
        print(" CHẤM TỰ ĐỘNG - IT4062 BÀI TẬP TUẦN 10 (TCP + poll)")
        print("=" * 70)
        if mk is None:
            print(" KHÔNG ĐẠT: không có Makefile. Tổng điểm: 0.00 / 10")
            return

        rows = []
        built, log = build(mk)
        if built:
            print(" [C1] (0.50) make tạo ./server và ./client ............ ĐẠT")
            rows.append(("C1", 0.5, True))
        else:
            print(" [C1] (0.50) make tạo ./server và ./client ............ KHÔNG ĐẠT")
            print("\n".join("      | " + x for x in log.splitlines()[-12:]))
            rows.append(("C1", 0.5, False))

        # ---- Cổng multiplexing ----
        gate_ok, gate_msgs, gate_warns = static_gate(mk)
        print(" [G1] Mã nguồn server có gọi poll() ... " + ("ĐẠT" if gate_ok else "VI PHẠM"))
        for m in gate_msgs:
            print("      -> " + m)
        if built and gate_ok:                  # G2/G3 chỉ để GV tham khảo, không trừ điểm
            ok3, probs = run_one_dynamic(mk)
            gate_warns += probs
        for m in gate_warns:
            print("      (lưu ý) " + m)
        gate_ok = gate_ok and built

        if built:
            for tid, pts, title, fn in TESTS:
                if wanted and tid not in wanted:
                    continue
                passed, msg = run_one(mk, fn)
                print(f" [{tid}] ({pts:.2f}) {title} ........ {'ĐẠT' if passed else 'KHÔNG ĐẠT'}")
                if not passed:
                    print(f"      -> {msg}")
                rows.append((tid, pts, passed))
        else:
            for tid, pts, title, _ in TESTS:
                rows.append((tid, pts, False))

        raw_total = round(sum(p for _, p, ok in rows if ok), 2)
        max_total = round(sum(p for _, p, _ in rows), 2)
        partial = " (chỉ các test đã chọn bằng --only)" if wanted else ""
        print("-" * 70)
        if not gate_ok and built:
            print(f" Điểm các test chức năng: {raw_total:.2f} / {max_total:.2f}{partial}")
            print(" VI PHẠM: server không dùng poll()")
            print(" => TỔNG ĐIỂM = 0.00 / 10.00")
        else:
            print(f" Tổng điểm tự động: {raw_total:.2f} / {max_total:.2f}{partial}")
        print(" (GV chấm thêm: chất lượng mã nguồn, xử lý bộ nhớ, trình bày.)")
        print("=" * 70)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def run_one_dynamic(mk):
    cx = Ctx(mk)
    try:
        try:
            return dynamic_gate(cx)
        except Exception as e:  # noqa: BLE001
            return False, [f"không kiểm tra được: {e}"]
    finally:
        cx.close()


if __name__ == "__main__":
    main()
