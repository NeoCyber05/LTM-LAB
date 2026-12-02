#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Bộ tự chấm IT4062 - Bài tập tuần 11: TCP server non-blocking (ioctl FIONBIO + select có timeout).

    python3 grade.py --zip HotenSV_MSSV_HW11.zip
    python3 grade.py --dir thu_muc_bai_lam [--only N1,N5]

CỔNG (vi phạm thì TỔNG ĐIỂM = 0):
  G1  Mã nguồn server (*.c, *.h trừ client.c) gọi select() và đặt non-blocking (FIONBIO hoặc O_NONBLOCK)
  G2  Không gọi fork/pthread/poll/epoll...
  G3  Khi chạy: socket lắng nghe và MỌI socket client đều non-blocking, 1 luồng, không tiến trình con
"""
import argparse
import glob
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


_C_TOKEN = re.compile(r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'""", re.S)


def strip_c(src):
    def repl(m):
        t = m.group(0)
        if t.startswith("/"):
            return " " + "\n" * t.count("\n")
        return t[0] * 2
    return _C_TOKEN.sub(repl, re.sub(r"\\\n", "", src))


FORBIDDEN = ["fork", "vfork", "clone", "pthread_create", "thrd_create", "poll", "ppoll",
             "epoll_create", "epoll_create1", "epoll_wait", "epoll_pwait"]
_FUNC_DEF = re.compile(r"\b(\w+)\s*\([^;{}()]*\)\s*\{")
O_NONBLOCK = 0o4000


def static_gate(root):
    msgs, allcode = [], ""
    for p in sorted(glob.glob(os.path.join(root, "**", "*.[ch]"), recursive=True)):
        if os.path.basename(p).lower() == "client.c":
            continue
        with open(p, encoding="utf-8", errors="replace") as f:
            code = strip_c(f.read())
        allcode += code + "\n"
        own = set(_FUNC_DEF.findall(code))
        for name in FORBIDDEN:
            if name not in own and re.search(rf"(?<![\w.>]){name}\s*\(", code):
                msgs.append(f"{os.path.basename(p)}: gọi {name}() (bị cấm)")
    if not re.search(r"(?<![\w.>])select\s*\(", allcode):
        msgs.append("không thấy lời gọi select()")
    if not re.search(r"\b(?:FIONBIO|O_NONBLOCK|SOCK_NONBLOCK|O_NDELAY)\b", allcode):
        msgs.append("không thấy đặt non-blocking (ioctl FIONBIO hoặc fcntl O_NONBLOCK)")
    return msgs


def status_field(pid, key):
    with open(f"/proc/{pid}/status") as f:
        for line in f:
            if line.startswith(key + ":"):
                return line.split()[1]
    return ""


def socket_flags(pid):
    out = []
    for fd in os.listdir(f"/proc/{pid}/fd"):
        try:
            if os.readlink(f"/proc/{pid}/fd/{fd}").startswith("socket:"):
                with open(f"/proc/{pid}/fdinfo/{fd}") as f:
                    out.append(int(re.search(r"flags:\s*(\d+)", f.read()).group(1), 8))
        except OSError:
            pass
    return out


def child_pids(pid):
    kids = []
    for d in os.listdir("/proc"):
        if d.isdigit():
            try:
                if status_field(d, "PPid") == str(pid):
                    kids.append(d)
            except OSError:
                pass
    return kids


def dynamic_gate(cx):
    srv = cx.server()
    pid, msgs = srv.proc.pid, []
    rs = [cx.raw(srv) for _ in range(5)]
    time.sleep(0.4)
    fl = socket_flags(pid)
    if len(fl) < 1 + len(rs):
        msgs.append(f"mở 5 kết nối nhưng server chỉ có {len(fl)} socket (chưa accept?)")
    if any(not f & O_NONBLOCK for f in fl):
        msgs.append(f"khi chạy, {sum(not f & O_NONBLOCK for f in fl)}/{len(fl)} socket của server còn ở chế độ blocking")
    if status_field(pid, "Threads") != "1":
        msgs.append(f"khi chạy, server có {status_field(pid, 'Threads')} luồng")
    if child_pids(pid):
        msgs.append("khi chạy, server có tiến trình con")
    return msgs


class Server:
    def __init__(self, bindir, run_dir, args=(), env=None):
        self.port = free_port()
        self.run_dir = run_dir
        self.log_path = os.path.join(run_dir, f"server_{self.port}.log")
        self.logf = open(self.log_path, "wb")
        self.proc = subprocess.Popen([os.path.join(bindir, "server"), str(self.port), *args],
                                     cwd=run_dir, stdin=subprocess.DEVNULL, stdout=self.logf, stderr=subprocess.STDOUT,
                                     start_new_session=True, env=env)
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


SHIM = r"""
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
static int lg = -1;
static void note(const char *what, long r) {           /* ghi: tên, kết quả, errno */
    int e = errno;
    if (lg < 0) { const char *p = getenv("SHIM_LOG"); if (p) lg = open_log(p); }
    char b[64];
    int n = snprintf(b, sizeof b, "%s %ld %d\n", what, r, r < 0 ? e : 0);
    if (lg >= 0 && write(lg, b, n) < 0) {}
    errno = e;
}
int accept(int a, struct sockaddr *b, socklen_t *c) {
    static int (*f)(int, struct sockaddr *, socklen_t *);
    if (!f) f = dlsym(RTLD_NEXT, "accept");
    int r = f(a, b, c); note("accept", r); return r;
}
int accept4(int a, struct sockaddr *b, socklen_t *c, int d) {
    static int (*f)(int, struct sockaddr *, socklen_t *, int);
    if (!f) f = dlsym(RTLD_NEXT, "accept4");
    int r = f(a, b, c, d); note("accept", r); return r;
}
ssize_t recv(int a, void *b, size_t n, int d) {
    static ssize_t (*f)(int, void *, size_t, int);
    if (!f) f = dlsym(RTLD_NEXT, "recv");
    ssize_t r = f(a, b, n, d); note("recv", r); return r;
}
ssize_t read(int a, void *b, size_t n) {
    static ssize_t (*f)(int, void *, size_t);
    if (!f) f = dlsym(RTLD_NEXT, "read");
    ssize_t r = f(a, b, n); note("recv", r); return r;
}
static ssize_t faulty(int a, const void *b, size_t n, int d) {   /* xen kẽ: gửi thiếu, rồi EWOULDBLOCK */
    static ssize_t (*f)(int, const void *, size_t, int);
    static unsigned k;
    if (!f) f = dlsym(RTLD_NEXT, "send");
    ssize_t r;
    if (!getenv("SHIM_SEND")) r = f(a, b, n, d);
    else if (++k % 2 == 0) { errno = EAGAIN; r = -1; }
    else r = f(a, b, n > 700 ? 700 : n, d);
    note("send", r);
    return r;
}
ssize_t send(int a, const void *b, size_t n, int d) { return faulty(a, b, n, d); }
int select(int n, fd_set *a, fd_set *b, fd_set *c, struct timeval *t) {
    static int (*f)(int, fd_set *, fd_set *, fd_set *, struct timeval *);
    if (!f) f = dlsym(RTLD_NEXT, "select");
    int r = f(n, a, b, c, t); note("select", r); return r;
}
""".replace("static void note", "#include <fcntl.h>\nstatic int open_log(const char *p) { return open(p, O_WRONLY | O_CREAT | O_APPEND, 0644); }\nstatic void note", 1)
EAGAIN = 11


class Ctx:
    def __init__(self, bindir):
        self.bindir, self.dir = bindir, tempfile.mkdtemp(prefix="hw11_run_")
        self.servers, self.raws = [], []

    def server(self, *args, env=None):
        s = Server(self.bindir, self.dir, args, env)
        self.servers.append(s)
        return s

    def shim_server(self, **extra):
        src, so = os.path.join(self.dir, "shim.c"), os.path.join(self.dir, "shim.so")
        with open(src, "w") as f:
            f.write(SHIM)
        r = subprocess.run(["gcc", "-shared", "-fPIC", "-O1", "-w", "-o", so, src, "-ldl"], stderr=subprocess.PIPE)
        if r.returncode != 0:
            raise Fail("bộ chấm không biên dịch được shim: " + r.stderr.decode()[-200:])
        self.calls = os.path.join(self.dir, "calls.log")
        return self.server(env=dict(os.environ, LD_PRELOAD=so, SHIM_LOG=self.calls,
                                    ASAN_OPTIONS="verify_asan_link_order=0", **extra))

    def read_calls(self, skip=0):
        if not os.path.exists(self.calls):
            return []
        with open(self.calls) as f:
            return [(a, int(b), int(c)) for a, b, c in (x.split() for x in f.read().splitlines())][skip:]

    def raw(self, srv):
        r = Raw(srv.port)
        self.raws.append(r)
        return r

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
def need(cond, msg):
    if not cond:
        raise Fail(msg)


def stop_run(srv, fn):
    """Tạm dừng server, gọi fn() để dồn sự kiện, rồi cho chạy tiếp."""
    os.kill(srv.proc.pid, signal.SIGSTOP)
    time.sleep(0.1)
    try:
        return fn()
    finally:
        time.sleep(0.2)
        os.kill(srv.proc.pid, signal.SIGCONT)


def t_args(cx):
    for prog, cases in (("server", [[], ["abc"], ["0"], ["70000"], ["5500", "0"], ["5500", "x"]]),
                        ("client", [[], ["127.0.0.1"], ["abc", "5500"], ["127.0.0.1", "99999"]])):
        for a in cases:
            try:
                r = subprocess.run([os.path.join(cx.bindir, prog)] + a, cwd=cx.dir, stdin=subprocess.DEVNULL,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=3)
            except subprocess.TimeoutExpired:
                raise Fail(f"./{prog} {' '.join(a)} không thoát")
            need(r.returncode > 0, f"./{prog} {' '.join(a)} phải thoát với mã lỗi khác 0")


def t_str(cx):
    srv = cx.server()
    rc, out = run_client(cx.bindir, cx.dir, srv.port, "1\nhust\nIT4062\nab$c\nabc\n\n3\n")
    need(rc == 0, f"mã thoát client {rc}, cần 0")
    need(out.count("Match") == 3 and "Mismatch" not in out, "cần đúng 3 dòng 'Check: Match'")
    need("non-alphanumeric" in out, "xâu sai phải nhận thông báo lỗi")


def t_file(cx):
    srv = cx.server()
    data = text_bytes(1_000_000)
    with open(os.path.join(cx.dir, "a.txt"), "wb") as f:
        f.write(data)
    rc, out = run_client(cx.bindir, cx.dir, srv.port, "2\na.txt\n3\n", 20)
    need(rc == 0 and md5u(data) in out and "Check: Match" in out, "gửi file 1 MB: MD5 không khớp")
    saved = [p for p in glob.glob(os.path.join(cx.dir, "received_files", "*")) if p.endswith("a.txt")]
    need(saved and open(saved[0], "rb").read() == data, "file lưu trong received_files/ không đúng nội dung")


def t_accept(cx):
    srv = cx.shim_server()
    skip = len(cx.read_calls())
    rs = stop_run(srv, lambda: [cx.raw(srv) for _ in range(20)])
    for i, r in enumerate(rs):
        need(r.ask_str(f"u{i}") == split_md5(f"u{i}".encode()), "trả lời sai")
    cs = [c for c in cx.read_calls(skip) if c[0] in ("accept", "select")]
    run = best = 0
    for what, r, _ in cs:
        run = run + 1 if what == "accept" and r >= 0 else (run if what == "accept" else 0)
        best = max(best, run)
    need(best >= 20, f"20 kết nối chờ sẵn: phải accept hết trong một lượt, nhưng mỗi lượt select chỉ accept tối đa {best}")
    need(any(w == "accept" and r < 0 and e == EAGAIN for w, r, e in cs), "chưa lặp accept() đến khi EWOULDBLOCK")


def t_recv(cx):
    srv = cx.shim_server()
    r = cx.raw(srv)
    need(r.ask_str("abc") == split_md5(b"abc"), "trả lời sai")
    skip = len(cx.read_calls())
    data = text_bytes(60_000)
    stop_run(srv, lambda: r.send(b"FILE 60000 x.txt\n" + data + b"STR 3\nxyz"))
    need(r.line() == md5u(data), "MD5 sai")
    need((r.line(), r.line()) == split_md5(b"xyz"), "yêu cầu dính sau file bị mất")
    cs = [c for c in cx.read_calls(skip) if c[0] in ("recv", "select")]
    sel = [i for i, c in enumerate(cs) if c[0] == "select"]
    need(len(sel) >= 1, "không thấy select()")
    bad = 0
    for i, j in zip(sel, sel[1:] + [len(cs)]):
        chunk = [c for c in cs[i + 1:j] if c[0] == "recv"]
        if chunk and chunk[-1][1] >= 0:
            bad += 1
    need(bad == 0, f"{bad} lượt đọc dừng khi chưa gặp EWOULDBLOCK (mỗi lượt phải recv đến khi hết dữ liệu)")


def t_slow(cx):
    srv = cx.server()
    a, b = cx.raw(srv), cx.raw(srv)
    a.send(b"STR 1")
    b.send(b"FILE 5000 b.txt\n" + b"x" * 100)
    time.sleep(0.2)
    t = time.time()
    need(cx.raw(srv).ask_str("abc") == split_md5(b"abc") and time.time() - t < 2, "client khác bị chặn")
    a.send(b"0\n0123456789")
    need((a.line(), a.line()) == split_md5(b"0123456789"), "client gửi rời rạc: trả lời sai")
    b.send(b"x" * 4900)
    need(b.line() == md5u(b"x" * 5000), "client gửi file rời rạc: MD5 sai")
    c = cx.raw(srv)
    for ch in b"STR 4\nabcd":
        c.send(bytes([ch]))
        time.sleep(0.005)
    need((c.line(), c.line()) == split_md5(b"abcd"), "gửi từng byte: trả lời sai")
    c.send(b"HELLO\n")
    need(c.line().startswith("Error") and c.closed(), "lệnh lạ: phải trả Error rồi đóng kết nối")


def t_noread(cx):
    srv = cx.server()
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
    s.connect(("127.0.0.1", srv.port))
    s.setblocking(False)
    blob, sent, end = b"STR 4\nabcd" * 40_000, 0, time.time() + 2
    while sent < len(blob) and time.time() < end:          # gửi dồn, không đọc phản hồi
        try:
            sent += s.send(blob[sent:sent + 65536])
        except BlockingIOError:
            time.sleep(0.01)
        except OSError:
            break
    t = time.time()
    need(cx.raw(srv).ask_str("abc") == split_md5(b"abc") and time.time() - t < 2,
         "một client không đọc phản hồi làm server bị chặn")
    s.close()
    need(srv.alive(), "server chết")
    # ép send() gửi thiếu rồi EWOULDBLOCK: phần còn lại phải được gửi khi select báo ghi được
    srv = cx.shim_server(SHIM_SEND="1")
    r, n = cx.raw(srv), 300
    r.send(b"STR 4\nabcd" * n)
    for i in range(n):
        try:
            got = (r.line(3), r.line(3))
        except Fail:
            raise Fail(f"send gửi thiếu/EWOULDBLOCK: chỉ nhận được {i}/{n} phản hồi (phần còn lại phải được gửi tiếp)")
        need(got == split_md5(b"abcd"), "send gửi thiếu: phản hồi bị hỏng")
    cs = [c for c in cx.read_calls() if c[0] in ("send", "select")]
    need(not any(x[0] == "send" and x[1] < 0 and y[0] == "send" for x, y in zip(cs, cs[1:])),
         "send trả EWOULDBLOCK mà vẫn gọi send ngay (quay vòng): phải đợi select báo ghi được")


def t_timeout(cx):
    srv = cx.server("2")
    rs = [cx.raw(srv) for _ in range(3)]
    t0 = time.time()
    while time.time() - t0 < 4.5:                          # có hoạt động: không được hết giờ
        need(srv.alive(), "server hết giờ dù client vẫn hoạt động")
        need(rs[0].ask_str("abc") == split_md5(b"abc"), "trả lời sai")
        time.sleep(0.7)
    t0 = time.time()
    try:
        rc = srv.proc.wait(timeout=6)
    except subprocess.TimeoutExpired:
        raise Fail("IdleSec = 2: sau 6 giây không có gì xảy ra, server vẫn chưa kết thúc")
    dt = time.time() - t0
    need(rc == 0, f"hết giờ phải thoát mã 0 (nhận {rc})")
    need(0.8 <= dt <= 4, f"hết giờ sau {dt:.1f}s kể từ lần hoạt động cuối, cần khoảng 2s")
    need(all(r.closed(1) for r in rs), "hết giờ phải đóng mọi kết nối")
    need(len(re.findall(r"Client disconnected", srv.log())) >= 3, "hết giờ: phải đóng từng client (log 'Client disconnected.')")


def t_many(cx):
    srv = cx.server()
    rs = [cx.raw(srv) for _ in range(150)]
    parallel(lambda i, r: need(r.ask_str(f"c{i}") == split_md5(f"c{i}".encode()), "trả lời sai"), rs, 20)
    for i, r in enumerate(rs):
        if i % 3 == 0:
            r.abort()
        elif i % 3 == 1:
            r.send(b"FILE 100 x\nabc")
            r.close()
    time.sleep(0.3)
    need(srv.alive(), "server chết khi client ngắt đột ngột")
    for i, r in enumerate(rs):
        if i % 3 == 2:
            need(r.ask_str("ok1") == split_md5(b"ok1"), "client còn lại bị ảnh hưởng")
    time.sleep(0.2)
    n = len(socket_flags(srv.proc.pid))
    need(n <= 52, f"rò rỉ socket: còn {n}, cần 51")        # 50 client + 1 lắng nghe
    t0 = cpu_ticks(srv.proc.pid)
    time.sleep(1)
    need(cpu_ticks(srv.proc.pid) - t0 <= 10, "khi rảnh server vẫn chiếm CPU (busy-wait, hoặc quên FD_CLR)")


def cpu_ticks(pid):
    with open(f"/proc/{pid}/stat") as f:
        p = f.read().rsplit(")", 1)[1].split()
    return int(p[11]) + int(p[12])


TESTS = [
    ("C2", 0.50, "Tham số dòng lệnh", t_args),
    ("M1", 1.00, "Gửi xâu", t_str),
    ("M2", 1.00, "Gửi file 1 MB", t_file),
    ("N1", 1.50, "accept đến EWOULDBLOCK", t_accept),
    ("N2", 1.00, "recv đến EWOULDBLOCK", t_recv),
    ("N3", 1.00, "Dữ liệu rời rạc không chặn client khác", t_slow),
    ("N4", 1.00, "send không chặn, gửi thiếu thì gửi tiếp", t_noread),
    ("N5", 1.50, "select hết giờ: đóng mọi socket, kết thúc", t_timeout),
    ("N6", 1.00, "150 kết nối, ngắt đột ngột, không rò rỉ", t_many),
]


# ---------------------------------------------------------------------------
# Điều phối
# ---------------------------------------------------------------------------
def find_makefile_dir(root):
    for d, dirs, files in os.walk(root):
        if "Makefile" in files or "makefile" in files:
            return d
        if d[len(root):].count(os.sep) >= 1:
            dirs[:] = []
    return None


def build(mk):
    for p in ["server", "client"] + glob.glob(os.path.join(mk, "*.o")):
        p = os.path.join(mk, p)
        if os.path.exists(p):
            os.remove(p)
    try:
        r = subprocess.run(["make"], cwd=mk, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
    except subprocess.TimeoutExpired:
        return False, "make chạy quá 120 giây"
    out = r.stdout.decode("utf-8", "replace")
    miss = [n for n in ("server", "client") if not os.access(os.path.join(mk, n), os.X_OK)]
    return r.returncode == 0 and not miss, out + (f"\nKhông tạo được: {', '.join(miss)}" if miss else "")


def run_one(mk, fn):
    cx = Ctx(mk)
    try:
        try:
            return True, fn(cx)
        except Fail as e:
            msg = str(e)
        except Exception as e:  # noqa: BLE001
            msg = f"lỗi không mong đợi: {type(e).__name__}: {e}"
        for s in cx.servers[-1:]:
            rc = s.proc.poll()
            if rc is not None and rc < 0:
                try:
                    msg += f"\n      (server đã chết vì tín hiệu {signal.Signals(-rc).name})"
                except ValueError:
                    pass
            tail = s.log().splitlines()[-5:]
            msg += "".join("\n      | " + x[:150] for x in tail)
        return False, msg
    finally:
        cx.close()


def main():
    ap = argparse.ArgumentParser(description="Bộ tự chấm IT4062 HW11 (non-blocking)")
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--zip", metavar="FILE.zip")
    g.add_argument("--dir", metavar="THU_MUC")
    ap.add_argument("--only", default="", help="chỉ chạy các test này, ví dụ N1,N5")
    args = ap.parse_args()
    wanted = {x.strip().upper() for x in args.only.split(",") if x.strip()}
    for tool in ("make", "gcc"):
        if not shutil.which(tool):
            sys.exit(f"Thiếu công cụ '{tool}'.")
    if args.zip and not re.match(r"^.+_\d{6,12}_HW11\.zip$", os.path.basename(args.zip)):
        print("[!] Tên file nộp nên có dạng HotenSV_MSSV_HW11.zip")

    work = tempfile.mkdtemp(prefix="hw11_src_")
    try:
        root = os.path.join(work, "src")
        if args.zip:
            with zipfile.ZipFile(args.zip) as z:
                z.extractall(root)
        else:
            shutil.copytree(args.dir, root)
        mk = find_makefile_dir(root)
        print("=" * 70 + "\n CHẤM TỰ ĐỘNG - IT4062 BÀI TẬP TUẦN 11 (TCP non-blocking + select)\n" + "=" * 70)
        if mk is None:
            print(" KHÔNG ĐẠT: không có Makefile. Tổng điểm: 0.00 / 10")
            return
        built, log = build(mk)
        print(f" [C1] (0.50) make tạo ./server và ./client ........ {'ĐẠT' if built else 'KHÔNG ĐẠT'}")
        if not built:
            print("\n".join("      | " + x for x in log.splitlines()[-12:]))
        rows = [(0.5, built)]
        viol = static_gate(mk)
        if built:
            ok, r = run_one(mk, dynamic_gate)
            viol += r if ok else [f"không kiểm tra được khi chạy: {r}"]
        print(" [G] Cổng non-blocking + select ........ " + ("VI PHẠM" if viol else "ĐẠT"))
        for m in viol:
            print("      -> " + m)
        for tid, pts, title, fn in TESTS:
            if wanted and tid not in wanted:
                continue
            ok, msg = run_one(mk, fn) if built else (False, "chưa biên dịch được")
            print(f" [{tid}] ({pts:.2f}) {title} ........ {'ĐẠT' if ok else 'KHÔNG ĐẠT'}", flush=True)
            if not ok:
                print(f"      -> {msg}")
            rows.append((pts, ok))
        total, mx = sum(p for p, o in rows if o), sum(p for p, _ in rows)
        print("-" * 70)
        if viol and built:
            print(f" Điểm các test: {total:.2f} / {mx:.2f}, nhưng VI PHẠM cổng non-blocking + select")
            print(" => TỔNG ĐIỂM = 0.00 / 10.00")
        else:
            print(f" Tổng điểm tự động: {total:.2f} / {mx:.2f}" + (" (chỉ các test --only)" if wanted else ""))
        print(" (GV chấm thêm: chất lượng mã nguồn.)\n" + "=" * 70)
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()
