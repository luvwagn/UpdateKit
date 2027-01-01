#!/bin/sh
# UpdateKit's proxy code against real proxies, on the host: pproxy
# (pip install pproxy) as HTTP, SOCKS4 and SOCKS5 proxies, with and without
# a login, in front of a web server and a TLS one. make proxy-test.
set -u
B=build
T=$(mktemp -d)
PIDS=""
cleanup() { for p in $PIDS; do kill "$p" 2>/dev/null; done; rm -rf "${T:?}"; }
trap cleanup EXIT INT TERM

mkdir -p "$T/www"
echo "UKPROXY-MARK plain" > "$T/www/mark.txt"
python3 -m http.server 18000 --bind 127.0.0.1 --directory "$T/www" >/dev/null 2>&1 & PIDS="$PIDS $!"
openssl req -x509 -newkey rsa:2048 -nodes -subj /CN=localhost -days 1 \
    -keyout "$T/key.pem" -out "$T/cert.pem" >/dev/null 2>&1
cat > "$T/tls.py" <<'EOF'
import http.server, ssl, sys, os
os.chdir(sys.argv[1])
class H(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a): pass
s = http.server.HTTPServer(("127.0.0.1", 18443), H)
c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(sys.argv[2], sys.argv[3])
s.socket = c.wrap_socket(s.socket, server_side=True)
s.serve_forever()
EOF
python3 "$T/tls.py" "$T/www" "$T/cert.pem" "$T/key.pem" >/dev/null 2>&1 & PIDS="$PIDS $!"
# (--auth 0: pproxy otherwise lets an address in for 30 days once it has
# logged in, and the wrong passwords below would pass)
i=0
for l in "http://127.0.0.1:18080" "http://127.0.0.1:18081#me:p@ss" "socks5://127.0.0.1:11080" \
         "socks5://127.0.0.1:11082#me:p@ss" "socks4://127.0.0.1:11081"; do
    i=$((i + 1))
    python3 -W ignore -m pproxy --auth 0 -l "$l" >"$T/pproxy$i.log" 2>&1 & PIDS="$PIDS $!"
done
# SOCKS4a: pproxy has only SOCKS4 (an address); OpenSSH's ssh -D has 4a,
# through an sshd of the test's own, if there is one
SSH4A=""
if command -v sshd >/dev/null && command -v ssh >/dev/null; then
    ssh-keygen -q -t ed25519 -N "" -f "$T/host" && ssh-keygen -q -t ed25519 -N "" -f "$T/user"
    cp "$T/user.pub" "$T/authorized_keys"
    mkdir -p /run/sshd 2>/dev/null
    "$(command -v sshd)" -D -p 12222 -h "$T/host" -o ListenAddress=127.0.0.1 \
        -o AuthorizedKeysFile="$T/authorized_keys" -o StrictModes=no -o PidFile=none >/dev/null 2>&1 & PIDS="$PIDS $!"
    sleep 1
    ssh -N -D 127.0.0.1:11083 -p 12222 -i "$T/user" -o StrictHostKeyChecking=no \
        -o UserKnownHostsFile=/dev/null -o BatchMode=yes "$(id -un)"@127.0.0.1 >/dev/null 2>&1 & PIDS="$PIDS $!"
    SSH4A=1
fi
# each listening, or what stopped it
up() { python3 -c "import socket,sys; socket.create_connection(('127.0.0.1', int(sys.argv[1])), 1)" "$1" 2>/dev/null; }
for port in 18000 18443 18080 18081 11080 11082 11081 ${SSH4A:+11083}; do
    n=0
    while ! up "$port" && [ $n -lt 20 ]; do sleep 0.5; n=$((n + 1)); done
    up "$port" || { echo "nothing listening on $port"; cat "$T"/pproxy*.log 2>/dev/null | head -20; }
done

fails=0
try() {   # want proxy url [tls]
    out=$("$B/proxy_live" "$2" "$3" ${4:-} 2>&1)
    if echo "$out" | grep -q -- "$1"; then
        echo "  ok   $2 ${4:-}"
    else
        echo "  FAIL $2 $3 ${4:-}: $(echo "$out" | head -1)"
        fails=$((fails + 1))
    fi
}
echo "proxies (the server named localhost: the proxy looks it up):"
try "UKPROXY-MARK" none                              http://localhost:18000/mark.txt
try "UKPROXY-MARK" http://127.0.0.1:18080            http://localhost:18000/mark.txt
try "UKPROXY-MARK" http://127.0.0.1:18080            http://localhost:18443/mark.txt tls
try "UKPROXY-MARK" "http://me:p%40ss@127.0.0.1:18081" http://localhost:18000/mark.txt
try "UKPROXY-MARK" "http://me:p%40ss@127.0.0.1:18081" http://localhost:18443/mark.txt tls
try "name and password" http://127.0.0.1:18081       http://localhost:18443/mark.txt tls
try "name and password" "http://me:wrong@127.0.0.1:18081" http://localhost:18443/mark.txt tls
try "UKPROXY-MARK" socks5h://127.0.0.1:11080         http://localhost:18000/mark.txt
try "UKPROXY-MARK" socks5h://127.0.0.1:11080         http://localhost:18443/mark.txt tls
try "UKPROXY-MARK" socks5://127.0.0.1:11080          http://127.0.0.1:18000/mark.txt
try "UKPROXY-MARK" "socks5h://me:p%40ss@127.0.0.1:11082" http://localhost:18443/mark.txt tls
try "name and password" socks5h://127.0.0.1:11082    http://localhost:18000/mark.txt
try "name and password" "socks5h://me:bad@127.0.0.1:11082" http://localhost:18000/mark.txt
try "UKPROXY-MARK" socks4://127.0.0.1:11081          http://127.0.0.1:18000/mark.txt
if [ -n "$SSH4A" ]; then
    echo "SOCKS4a and SOCKS5 through OpenSSH (ssh -D):"
    try "UKPROXY-MARK" socks4a://127.0.0.1:11083     http://localhost:18000/mark.txt
    try "UKPROXY-MARK" socks4a://127.0.0.1:11083     http://localhost:18443/mark.txt tls
    try "UKPROXY-MARK" socks5h://127.0.0.1:11083     http://localhost:18443/mark.txt tls
else
    echo "(SOCKS4a not tried: no OpenSSH here)"
fi
try "no connection" http://127.0.0.1:18099           http://localhost:18000/mark.txt
[ "$fails" = 0 ] && echo "proxies: all passed" || echo "proxies: $fails failed"
exit "$fails"
