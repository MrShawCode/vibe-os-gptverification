import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(('127.0.0.1', 12340))
while True:
    data, addr = s.recvfrom(4096)
    if not data:
        continue
    s.sendto(data, addr)
