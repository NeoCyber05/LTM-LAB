#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Test Suite tự động cho bài tập HW5 (IT4062 - Lập trình mạng)
Ứng dụng Socket UDP Đăng nhập, Quản lý tài khoản & Mã hóa Mật khẩu SHA-256
"""

import subprocess
import os
import sys
import time
import socket
import hashlib

WORK_DIR = os.path.dirname(os.path.abspath(__file__))
SERVER_BIN = os.path.join(WORK_DIR, "server")
CLIENT_BIN = os.path.join(WORK_DIR, "client")
ACCOUNT_FILE = os.path.join(WORK_DIR, "account.txt")

# Tự động nhận diện file thực thi mẫu nếu server/client chưa có
if not os.path.exists(SERVER_BIN) and os.path.exists(os.path.join(WORK_DIR, "server_sample")):
    SERVER_BIN = os.path.join(WORK_DIR, "server_sample")
if not os.path.exists(CLIENT_BIN) and os.path.exists(os.path.join(WORK_DIR, "client_sample")):
    CLIENT_BIN = os.path.join(WORK_DIR, "client_sample")

def get_free_port():
    """Tìm một cổng UDP còn trống trong hệ thống"""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(('', 0))
        return s.getsockname()[1]

def restore_account_file():
    """Khôi phục nội dung file account.txt mẫu ban đầu"""
    content = "hust hust123 1\nsoict soict123 0\nadmin admin123 1\nguest guest123 1\n"
    with open(ACCOUNT_FILE, "w", encoding="utf-8") as f:
        f.write(content)

def test_compilation():
    global SERVER_BIN, CLIENT_BIN
    print("\n--- Test 1: Kiểm tra biên dịch Makefile / File thực thi (2.0đ) ---")
    makefile_path = os.path.join(WORK_DIR, "Makefile")
    if os.path.exists(makefile_path):
        proc_clean = subprocess.run(["make", "clean"], cwd=WORK_DIR, capture_output=True, text=True)
        assert proc_clean.returncode == 0, f"make clean thất bại: {proc_clean.stderr}"

        proc_make = subprocess.run(["make", "all"], cwd=WORK_DIR, capture_output=True, text=True)
        assert proc_make.returncode == 0, f"make thất bại:\n{proc_make.stderr}"
        SERVER_BIN = os.path.join(WORK_DIR, "server")
        CLIENT_BIN = os.path.join(WORK_DIR, "client")
        assert os.path.exists(SERVER_BIN), "File thực thi 'server' không tồn tại sau khi make!"
        assert os.path.exists(CLIENT_BIN), "File thực thi 'client' không tồn tại sau khi make!"
        print("✔ Makefile biên dịch thành công tạo cả 'server' và 'client'.")
    else:
        assert os.path.exists(SERVER_BIN), f"Không tìm thấy file thực thi server ({os.path.basename(SERVER_BIN)})!"
        assert os.path.exists(CLIENT_BIN), f"Không tìm thấy file thực thi client ({os.path.basename(CLIENT_BIN)})!"
        os.chmod(SERVER_BIN, 0o755)
        os.chmod(CLIENT_BIN, 0o755)
        print(f"✔ Đã phát hiện file thực thi có sẵn '{os.path.basename(SERVER_BIN)}' và '{os.path.basename(CLIENT_BIN)}' sẵn sàng kiểm thử.")

def test_argument_handling():
    print("\n--- Test 2: Kiểm tra xử lý đối số dòng lệnh & Cổng (1.0đ) ---")
    # Server thiếu tham số
    p = subprocess.run([SERVER_BIN], capture_output=True, text=True)
    assert p.returncode != 0, "Server không truyền đối số phải thoát với mã lỗi khác 0!"

    # Server cổng không hợp lệ
    p = subprocess.run([SERVER_BIN, "99999"], capture_output=True, text=True)
    assert p.returncode != 0, "Server cổng > 65535 phải thoát với mã lỗi!"

    p = subprocess.run([SERVER_BIN, "abc"], capture_output=True, text=True)
    assert p.returncode != 0, "Server cổng không phải là số phải thoát với mã lỗi!"

    # Client thiếu tham số
    p = subprocess.run([CLIENT_BIN], capture_output=True, text=True)
    assert p.returncode != 0, "Client không truyền đối số phải thoát với mã lỗi!"

    p = subprocess.run([CLIENT_BIN, "127.0.0.1"], capture_output=True, text=True)
    assert p.returncode != 0, "Client thiếu cổng phải thoát với mã lỗi!"

    # Client IP không hợp lệ
    p = subprocess.run([CLIENT_BIN, "999.999.999.999", "5500"], capture_output=True, text=True)
    assert p.returncode != 0, "Client IP không hợp lệ phải thoát với mã lỗi!"

    print("✔ Xử lý tham số dòng lệnh và tính hợp lệ IP/Port chính xác.")

def test_login_scenarios():
    print("\n--- Test 3: Kịch bản xác thực và Quản lý tài khoản (2.5đ) ---")
    restore_account_file()
    port = get_free_port()

    server = subprocess.Popen(
        [SERVER_BIN, str(port)],
        cwd=WORK_DIR,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL
    )
    time.sleep(0.3)

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(2.0)

    def send_recv(msg):
        sock.sendto(msg.encode(), ('127.0.0.1', port))
        data, _ = sock.recvfrom(2048)
        return data.decode().strip()

    try:
        # Case 1: Đăng nhập đúng hust
        r1 = send_recv("hust")
        assert "Insert password" in r1, f"Kỳ vọng 'Insert password', nhận: {r1}"
        r2 = send_recv("hust123")
        assert r2 == "OK", f"Kỳ vọng 'OK', nhận: {r2}"
        send_recv("bye")  # Logout hust

        # Case 2: Đăng nhập sai pass lần 1
        r1 = send_recv("hust")
        assert "Insert password" in r1
        r2 = send_recv("hust12")
        assert r2 == "Not OK", f"Kỳ vọng 'Not OK', nhận: {r2}"

        # Case 3: Đăng nhập sai liên tiếp lần 2 và lần 3 -> Block
        r1 = send_recv("hust")
        assert "Insert password" in r1
        r2 = send_recv("hust12")
        assert r2 == "Not OK"

        r1 = send_recv("hust")
        assert "Insert password" in r1
        r3 = send_recv("Hust12")
        assert r3 == "Account is blocked", f"Kỳ vọng 'Account is blocked', nhận: {r3}"

        # Kiểm tra file account.txt phải cập nhật status = 0 cho hust
        with open(ACCOUNT_FILE, "r", encoding="utf-8") as f:
            lines = f.readlines()
        hust_line = [l.strip() for l in lines if l.startswith("hust ")][0]
        assert hust_line.endswith(" 0"), f"File account.txt phải cập nhật status = 0: {hust_line}"

        # Case 4: Đăng nhập tài khoản bị block hoặc chưa kích hoạt (soict status = 0)
        r1 = send_recv("soict")
        assert "Insert password" in r1
        r2 = send_recv("Soict123")
        assert r2 == "Account not ready", f"Kỳ vọng 'Account not ready', nhận: {r2}"

        print("✔ Đăng nhập thành công, đăng nhập sai, tự động khóa sau 3 lần và 'Account not ready' đều chính xác.")
    finally:
        sock.close()
        server.terminate()
        server.wait()

def test_encoding_and_error():
    print("\n--- Test 4: Mã hóa Mật khẩu SHA-256 & Bắt lỗi xâu ký tự (2.5đ) ---")
    restore_account_file()
    port = get_free_port()

    server = subprocess.Popen(
        [SERVER_BIN, str(port)],
        cwd=WORK_DIR,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL
    )
    time.sleep(0.3)

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(2.0)

    def send_recv(msg):
        sock.sendto(msg.encode(), ('127.0.0.1', port))
        data, _ = sock.recvfrom(2048)
        return data.decode().strip()

    try:
        # Đăng nhập
        send_recv("hust")
        res_ok = send_recv("hust123")
        assert res_ok == "OK", "Đăng nhập thất bại"

        # 1) Test chuỗi '1a2b3cd'
        expected_hash1 = hashlib.sha256("1a2b3cd".encode()).hexdigest()
        r1 = send_recv("1a2b3cd")
        assert r1 == expected_hash1, f"Hash 1a2b3cd sai. Kỳ vọng {expected_hash1}, nhận {r1}"

        # 2) Test chuỗi '123'
        expected_hash2 = hashlib.sha256("123".encode()).hexdigest()
        r2 = send_recv("123")
        assert r2 == expected_hash2, f"Hash 123 sai. Kỳ vọng {expected_hash2}, nhận {r2}"

        # 3) Test chuỗi 'abcd'
        expected_hash3 = hashlib.sha256("abcd".encode()).hexdigest()
        r3 = send_recv("abcd")
        assert r3 == expected_hash3, f"Hash abcd sai. Kỳ vọng {expected_hash3}, nhận {r3}"

        # 4) Test chuỗi 'Ab15CD$' chứa ký tự đặc biệt -> Phải trả về 'Error'
        r4 = send_recv("Ab15CD$")
        assert r4 == "Error", f"Kỳ vọng 'Error', nhận: {r4}"

        # 5) Test chuỗi chứa khoảng trắng 'hello world' -> Phải trả về 'Error'
        r5 = send_recv("hello world")
        assert r5 == "Error", f"Kỳ vọng 'Error' với khoảng trắng, nhận: {r5}"

        print("✔ Tính toán SHA-256 mã hóa chính xác 100% và lọc ký tự không hợp lệ báo 'Error'.")
    finally:
        sock.close()
        server.terminate()
        server.wait()

def test_full_client_scenario():
    print("\n--- Test 5: Tích hợp hoàn chỉnh Client và Server theo kịch bản mẫu (1.0đ) ---")
    restore_account_file()
    port = get_free_port()

    server = subprocess.Popen(
        [SERVER_BIN, str(port)],
        cwd=WORK_DIR,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL
    )
    time.sleep(0.3)

    client_input = "hust\nhust123\n1a2b3cd\n123\nabcd\nAb15CD$\nbye\n"
    client = subprocess.Popen(
        [CLIENT_BIN, "127.0.0.1", str(port)],
        cwd=WORK_DIR,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True
    )

    try:
        stdout, stderr = client.communicate(input=client_input, timeout=4)
        assert client.returncode == 0, f"Client kết thúc với mã lỗi khác 0: {client.returncode}, stderr: {stderr}"

        expected_tokens = [
            "username:",
            "password:",
            "OK",
            "fdef822088214fe045b7bccaabe13faaffcb2e107f13c55bd22ba78bc1a87f20",
            "a665a45920422f9d417e4867efdc4fb8a04a1f3fff1fa07e998e86f7f7a27ae3",
            "88d4266fd4e6338d13b845fcf289579d209c897823b9217da3e161936f031589",
            "Error",
            "Goodbye hust"
        ]

        for token in expected_tokens:
            assert token.lower() in stdout.lower(), f"Khác biệt output: kỳ vọng tìm thấy '{token}' trong stdout:\n{stdout}"

        print("✔ Toàn bộ kịch bản Client - Server tương tác chuẩn xác tuyệt đối.")
    finally:
        server.terminate()
        server.wait()

def test_empty_string_exit():
    print("\n--- Test 6: Thoát ứng dụng với chuỗi rỗng (Enter) (1.0đ) ---")
    restore_account_file()
    port = get_free_port()

    server = subprocess.Popen(
        [SERVER_BIN, str(port)],
        cwd=WORK_DIR,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL
    )
    time.sleep(0.3)

    client_input = "hust\nhust123\n1a2b3cd\n\n"
    client = subprocess.Popen(
        [CLIENT_BIN, "127.0.0.1", str(port)],
        cwd=WORK_DIR,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True
    )

    try:
        stdout, _ = client.communicate(input=client_input, timeout=4)
        assert client.returncode == 0, "Client thoát khi nhập chuỗi rỗng phải có returncode 0"
        assert "Goodbye hust" in stdout, f"Kỳ vọng 'Goodbye hust', nhận: {stdout}"
        print("✔ Nhập chuỗi rỗng thoát sạch sẽ với thông điệp 'Goodbye hust'.")
    finally:
        server.terminate()
        server.wait()

def test_concurrent_clients():
    print("\n--- Test 7: Kiểm tra phục vụ đồng thời nhiều Client cùng lúc (1.0đ) ---")
    restore_account_file()
    port = get_free_port()

    server = subprocess.Popen(
        [SERVER_BIN, str(port)],
        cwd=WORK_DIR,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL
    )
    time.sleep(0.3)

    # Khởi tạo 2 socket UDP độc lập tượng trưng cho 2 client khác nhau
    s1 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s2 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s1.settimeout(2.0)
    s2.settimeout(2.0)

    try:
        # Client 1 gửi username hust
        s1.sendto("hust".encode(), ('127.0.0.1', port))
        r1, _ = s1.recvfrom(2048)
        assert "Insert password" in r1.decode()

        # Client 2 gửi username admin xen kẽ
        s2.sendto("admin".encode(), ('127.0.0.1', port))
        r2, _ = s2.recvfrom(2048)
        assert "Insert password" in r2.decode()

        # Client 1 đăng nhập hust123 -> OK
        s1.sendto("hust123".encode(), ('127.0.0.1', port))
        r1, _ = s1.recvfrom(2048)
        assert r1.decode().strip() == "OK"

        # Client 2 đăng nhập admin123 -> OK
        s2.sendto("admin123".encode(), ('127.0.0.1', port))
        r2, _ = s2.recvfrom(2048)
        assert r2.decode().strip() == "OK"

        # Client 1 mã hóa xâu 1a2b3cd
        s1.sendto("1a2b3cd".encode(), ('127.0.0.1', port))
        r1, _ = s1.recvfrom(2048)
        assert r1.decode().strip() == hashlib.sha256("1a2b3cd".encode()).hexdigest()

        # Client 2 mã hóa xâu 123
        s2.sendto("123".encode(), ('127.0.0.1', port))
        r2, _ = s2.recvfrom(2048)
        assert r2.decode().strip() == hashlib.sha256("123".encode()).hexdigest()

        # Client 1 thoát trước
        s1.sendto("bye".encode(), ('127.0.0.1', port))
        r1, _ = s1.recvfrom(2048)
        assert r1.decode().strip() == "Goodbye hust"

        # Client 2 vẫn hoạt động bình thường và mã hóa tiếp
        s2.sendto("abcd".encode(), ('127.0.0.1', port))
        r2, _ = s2.recvfrom(2048)
        assert r2.decode().strip() == hashlib.sha256("abcd".encode()).hexdigest()

        # Client 2 thoát
        s2.sendto("bye".encode(), ('127.0.0.1', port))
        r2, _ = s2.recvfrom(2048)
        assert r2.decode().strip() == "Goodbye admin"

        print("✔ Server phục vụ mượt mà và độc lập đồng thời nhiều Client qua UDP socket.")
    finally:
        s1.close()
        s2.close()
        server.terminate()
        server.wait()

def main():
    print("=======================================================================")
    print("   BỘ KIỂM THỬ TỰ ĐỘNG HW5 (IT4062 - UDP SOCKET AUTH & SHA-256)       ")
    print("=======================================================================")

    tests = [
        test_compilation,
        test_argument_handling,
        test_login_scenarios,
        test_encoding_and_error,
        test_full_client_scenario,
        test_empty_string_exit,
        test_concurrent_clients,
    ]

    passed = 0
    for t in tests:
        try:
            t()
            passed += 1
        except AssertionError as e:
            print(f"❌ THẤT BẠI: {e}")
        except Exception as e:
            print(f"❌ LỖI KHÔNG MONG MUỐN: {e}")

    print("\n=======================================================================")
    print(f"KẾT QUẢ: {passed}/{len(tests)} bài kiểm thử thành công.")
    restore_account_file()
    if passed == len(tests):
        print("ĐÁNH GIÁ: ĐẠT ĐIỂM TỐI ĐA 10.0 / 10.0 (XUẤT SẮC)")
        sys.exit(0)
    else:
        sys.exit(1)

if __name__ == "__main__":
    main()
