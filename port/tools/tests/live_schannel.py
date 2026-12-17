"""Exercise Schannel and OpenSSL on loopback. No game, accounts or installed test roots."""
import os
from pathlib import Path
import shutil
import socket
import ssl
import subprocess
import tempfile


OPENSSL_DLLS = ("libcrypto-3-x64.dll", "libssl-3-x64.dll")


def library_dir():
    # A release check must never silently switch from its packaged DLLs to a host copy.
    if "HALO3_TEST_OPENSSL_DIR" in os.environ:
        selected = Path(os.environ["HALO3_TEST_OPENSSL_DIR"])
        if not selected.is_absolute() or not all((selected / dll).is_file() for dll in OPENSSL_DLLS):
            raise RuntimeError("HALO3_TEST_OPENSSL_DIR must contain both packaged x64 OpenSSL 3 DLLs")
        return selected
    # The Windows runner has a standalone OpenSSL distribution. Git for Windows
    # installations do not all include an x64 libssl in mingw64/bin.
    programs = Path(os.environ["ProgramFiles"])
    candidates = [programs / folder for folder in (
        "Git/mingw64/bin", "Git/ucrt64/bin", "OpenSSL/bin", "OpenSSL-Win64/bin",
        "Git/mingw64/libexec/git-core")]
    exe = shutil.which("openssl")
    if exe:
        candidates.append(Path(exe).resolve().parent)
    for folder in candidates:
        if all((folder / dll).is_file() for dll in OPENSSL_DLLS):
            return folder
    raise RuntimeError("Set HALO3_TEST_OPENSSL_DIR to the folder with both x64 OpenSSL 3 DLLs")


def make_server(tmp):
    # Generate throwaway certificates without installing anything in the Windows store.
    openssl = shutil.which("openssl") or Path(os.environ["ProgramFiles"]) / "Git/usr/bin/openssl.exe"

    def run(*args):
        subprocess.run([openssl, *args], cwd=tmp, check=True, timeout=10, stdout=subprocess.DEVNULL)

    key = ["-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes"]
    run("req", "-x509", *key, "-days", "1", "-subj", "/CN=Live test root",
        "-addext", "basicConstraints=critical,CA:TRUE", "-keyout", "ca.key", "-out", "ca.pem")
    run("req", "-new", *key, "-subj", "/CN=Live test issuer", "-keyout", "issuer.key", "-out", "issuer.csr")
    (tmp / "issuer.ext").write_text("basicConstraints=critical,CA:TRUE,pathlen:0\nkeyUsage=keyCertSign\n",
                                    encoding="ascii")
    run("x509", "-req", "-days", "1", "-in", "issuer.csr", "-CA", "ca.pem", "-CAkey", "ca.key",
        "-set_serial", "1", "-extfile", "issuer.ext", "-out", "issuer.pem")
    run("req", "-new", *key, "-subj", "/CN=localhost", "-keyout", "server.key", "-out", "server.csr")
    (tmp / "server.ext").write_text("subjectAltName=DNS:localhost\nextendedKeyUsage=serverAuth\n", encoding="ascii")
    run("x509", "-req", "-days", "1", "-in", "server.csr", "-CA", "issuer.pem", "-CAkey", "issuer.key",
        "-set_serial", "2", "-extfile", "server.ext", "-out", "server.pem")
    # A server-provided intermediate can build the chain. Even a server-provided
    # root must never become a trust anchor without an explicit local trust source.
    (tmp / "chain.pem").write_bytes(b"".join((tmp / name).read_bytes()
                                            for name in ("server.pem", "issuer.pem", "ca.pem")))
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_cert_chain(tmp / "chain.pem", tmp / "server.key")
    return ctx


def exchange(tmp, ctx, version, host, trust):
    with socket.socket() as listener:
        listener.settimeout(6)
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        port = str(listener.getsockname()[1])
        with subprocess.Popen([tmp / "client.exe", port, version, host, trust], cwd=tmp) as client:
            raw, _ = listener.accept()
            raw.settimeout(5)
            if trust == "disconnect":
                # Drop the connection after the client starts TLS, before it sees a certificate.
                with raw:
                    if not raw.recv(1):
                        raise AssertionError("client did not start TLS")
                if client.wait(timeout=5):
                    raise AssertionError(f"{version} disconnect failed")
                print(f"{version} handshake disconnect passed")
                return
            try:
                conn = ctx.wrap_socket(raw, server_side=True)
            except ssl.SSLError:
                # OpenSSL verifies the chain during the handshake. Its client must
                # independently report the specific certificate error to pass.
                if version != "openssl" or (host == "localhost" and trust == "ca.pem") or client.wait(timeout=5):
                    raise
                print(f"{version} {host} {trust} rejected during handshake")
                return
            with conn:
                protocol = conn.version()
                if version == "v4" and protocol != "TLSv1.2":
                    raise AssertionError(f"unexpected v4 protocol {protocol}")
                if host == "localhost" and trust == "ca.pem":
                    if conn.recv(4) != b"ping":
                        raise AssertionError("missing client request")
                    conn.sendall(b"pong")
                else:
                    # Rejecting the certificate closes the socket without close_notify.
                    # Windows can reset it if a TLS 1.3 session ticket was still queued.
                    try:
                        if conn.recv(1):
                            raise AssertionError("client sent data to an unverified server")
                    except ConnectionResetError:
                        pass
            if client.wait(timeout=5):
                raise AssertionError(f"{version} {host} {trust} failed")
        print(f"{version} {protocol} {host} {trust} passed")


def main():
    with tempfile.TemporaryDirectory(prefix="Halo 3 TLS ü ") as folder:
        tmp = Path(folder)
        source = Path(__file__).resolve().with_suffix(".c")
        subprocess.run(["clang", "-std=c17", "-fms-extensions", "-Wall", "-Wextra", "-Werror",
                        source, "-o", "client.exe"], cwd=tmp, check=True)
        subprocess.run([tmp / "client.exe"], cwd=tmp, check=True, timeout=5)
        ctx = make_server(tmp)
        libdir = library_dir()
        private = tmp / "openssl"
        private.mkdir()
        for name in OPENSSL_DLLS:
            subprocess.run([tmp / "client.exe", "unavailable"], cwd=libdir, check=True, timeout=5)
            shutil.copyfile(libdir / name, private / name)
        for version in ("native", "v4", "openssl"):
            exchange(tmp, ctx, version, "localhost", "ca.pem")
            exchange(tmp, ctx, version, "wrong.invalid", "ca.pem")
            exchange(tmp, ctx, version, "localhost", "system")
            exchange(tmp, ctx, version, "localhost", "disconnect")
        ctx.maximum_version = ssl.TLSVersion.TLSv1_2
        exchange(tmp, ctx, "openssl", "localhost", "ca.pem")
    print("Windows Schannel and OpenSSL tests passed")


if __name__ == "__main__":
    main()
