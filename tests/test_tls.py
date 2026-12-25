#!/usr/bin/env python3
"""Local offline TLS fixture: real 32-bit BearSSL, generated CA/server certs.
Needs openssl, gcc/ld with i386 targets, Python ssl, Linux IA32 execution
(or TLS_TEST_NATIVE=1 for a host-native handshake fixture). Hardware RNG must
be exposed by the CPU or emulator.
No real websites or credentials are used.
"""
import os, subprocess as sp, tempfile, socket, ssl, threading, shlex
from pathlib import Path
root = Path(__file__).resolve().parents[1]
def run(*args, **kwargs):
    return sp.run(args, check=True, cwd=root, **kwargs)
def quiet(*args):
    run(*args, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
run("make","-C","tls","-j4")
run("make","-C","third_party/bearssl-0.6","-j4","build/brssl")
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    def path(name): return str(d / name)
    for tag in ("good","other"):
        quiet("openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","30",
              "-subj","/CN=Local test CA "+tag,"-addext","basicConstraints=critical,CA:TRUE",
              "-addext","keyUsage=critical,keyCertSign,cRLSign","-keyout",path(tag+".key"),"-out",path(tag+".crt"))
        quiet("openssl","req","-newkey","rsa:2048","-nodes","-subj","/CN=test.local",
              "-keyout",path(tag+"-server.key"),"-out",path(tag+".csr"))
        (d/"ext").write_text("subjectAltName=DNS:test.local\nbasicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=serverAuth\n")
        quiet("openssl","x509","-req","-days","2","-in",path(tag+".csr"),
              "-CA",path(tag+".crt"),"-CAkey",path(tag+".key"),"-CAcreateserial",
              "-extfile",path("ext"),"-out",path(tag+"-server.crt"))
    with open(d/"anchors.h","w") as out:
        run("third_party/bearssl-0.6/build/brssl","ta",path("good.crt"),stdout=out)
    native = os.environ.get("TLS_TEST_NATIVE") == "1"
    flags = ["-O2","-ffreestanding","-fno-pie","-fno-pic","-fno-stack-protector"]
    if not native:
        flags += ["-m32"]
    run("gcc",*flags,"-Itls/freestanding","-Ithird_party/bearssl-0.6/inc",'-DTLS_TRUST_HEADER="'+path("anchors.h")+'"',
        "-c","tls/tls_client.c","-o",path("tls.o"))
    if native:
        # Override the host library's automatic OS seeder so this fixture
        # depends only on the explicitly injected hardware seed as RTOS does.
        run("gcc",*flags,"-DBR_USE_URANDOM=0","-DBR_USE_WIN32_RAND=0","-DBR_RDRAND=0",
            "-Ithird_party/bearssl-0.6/inc","-Ithird_party/bearssl-0.6/src",
            "-c","third_party/bearssl-0.6/src/rand/sysrng.c","-o",path("sysrng.o"))
        run("gcc",*flags,"-DTLS_TEST_NATIVE","-c","tests/tls_i386_client.c","-o",path("client.o"))
        run("gcc",*flags,"-c","tls/hw_random.c","-o",path("hw.o"))
        run("gcc","-no-pie","-o",path("client"),path("client.o"),path("tls.o"),path("hw.o"),
            path("sysrng.o"),"third_party/bearssl-0.6/build/libbearssl.a")
        print("Using native host TLS fixture (system seeder disabled)",flush=True)
    else:
        run("gcc",*flags,"-c","tests/tls_i386_client.c","-o",path("client.o"))
        run("gcc","-m32","-c","tests/tls_i386_start.S","-o",path("start.o"))
        run("ld","-m","elf_i386","-o",path("client"),path("start.o"),path("client.o"),path("tls.o"),"tls/libtls-i386.a")
    def test(label,expected,host="test.local",mode="ok",tag="good",tls13=False,abrupt=False,large=False,partial=False,chunked=False,close_delimited=False):
        server,client=socket.socketpair()
        server.settimeout(5)
        sni=[]
        def serve():
            try:
                ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
                ctx.minimum_version=ssl.TLSVersion.TLSv1_3 if tls13 else ssl.TLSVersion.TLSv1_2
                ctx.maximum_version=ssl.TLSVersion.TLSv1_3 if tls13 else ssl.TLSVersion.TLSv1_2
                ctx.load_cert_chain(path(tag+"-server.crt"),path(tag+"-server.key"))
                ctx.set_servername_callback(lambda _,name,__ : sni.append(name))
                with ctx.wrap_socket(server,server_side=True) as conn:
                    data=b""
                    while b"\r\n\r\n" not in data:
                        chunk=conn.recv(4096)
                        if not chunk: return
                        data+=chunk
                    body=b"x"*(64000 if large else 200)
                    if chunked:
                        wire=b"HTTP/1.0 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"+format(len(body),"x").encode()+b"\r\n"+body+b"\r\n0\r\n\r\n"
                    elif close_delimited:
                        wire=b"HTTP/1.0 200 OK\r\n\r\n"+body
                    else:
                        wire=b"HTTP/1.0 200 OK\r\nContent-Length: "+str(len(body)).encode()+b"\r\n\r\n"+body
                    conn.sendall(wire[:-10] if partial else wire)
                    if abrupt: os.close(conn.detach())
                    else: conn.unwrap().close()
            except (OSError,ssl.SSLError):
                pass
            finally: server.close()
        th=threading.Thread(target=serve,daemon=True)
        th.start()
        with client:
            result=sp.run(([] if native else shlex.split(os.environ.get("I386_RUNNER", "")))+[path("client"),host,mode],stdin=client,stdout=client,stderr=sp.PIPE,timeout=10)
        th.join(6)
        assert result.returncode==expected,(label,result.returncode,expected,result.stderr)
        if expected==0: assert sni==[host],sni
        print("PASS:",label)
    test("trusted TLS 1.2 server; verified DNS hostname and SNI",0)
    test("wrong hostname",11,host="wrong.local")
    test("untrusted CA",11,tag="other")
    test("expired certificate",11,mode="expired")
    test("not-yet-valid certificate",11,mode="notyet")
    test("missing hardware-clock value",13,mode="clock")
    test("missing entropy",12,mode="random")
    test("TLS 1.3-only server fails closed",10,tls13=True)
    test("complete Content-Length response does not need TLS shutdown",0,abrupt=True)
    test("complete chunked response does not need TLS shutdown",0,abrupt=True,chunked=True)
    test("truncated Content-Length response fails",14,abrupt=True,partial=True)
    test("truncated chunked response fails",14,abrupt=True,partial=True,chunked=True)
    test("close-delimited response needs TLS close_notify",14,abrupt=True,close_delimited=True)
    test("close-delimited response with TLS close_notify",0,close_delimited=True)
    test("large authenticated response capped at 48000 bytes",0,mode="trunc",large=True)
