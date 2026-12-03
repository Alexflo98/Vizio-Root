#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the real worker as a local process with an explicit rehearsal lease FD.

The production acquisition branch is compiled, not executed. No device,
module, SSH or TV is used. A regular file cannot satisfy the production branch.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import selectors
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

RUN = "1234567890abcdef" * 2
RECEIPT = ("profile=mg186-mute-modules-v1\nrun=" + RUN +
           "\ntargets=ram_log_probe,mtk_mod\n").encode()
HELLO = ("MG186-HELD-READ-REHEARSAL-1 " + RUN + "\n").encode()
SOURCE = Path(__file__).with_name("held_read_worker.c")
MODE = "sanitize"


def exact(stream, count, timeout=3):
    data = bytearray()
    deadline = time.monotonic() + timeout
    with selectors.DefaultSelector() as selector:
        selector.register(stream, selectors.EVENT_READ)
        while len(data) < count:
            left = deadline - time.monotonic()
            if left <= 0 or not selector.select(left):
                raise TimeoutError("Local fixture read timed out")
            part = os.read(stream.fileno(), count - len(data))
            if not part:
                raise EOFError(bytes(data))
            data.extend(part)
    return bytes(data)


def frame(argv, cap=65536, timeout=1000):
    body = b"".join(os.fsencode(arg) + b"\0" for arg in argv)
    return struct.pack("!III", len(body), cap, timeout) + body


def reply(proc):
    status, output_size, error_size = struct.unpack("!III", exact(proc.stdout, 12))
    if output_size > 131072 or error_size > 4096:
        raise ValueError("Invalid response lengths")
    return status, exact(proc.stdout, output_size), exact(proc.stdout, error_size)


class WorkerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="held-worker-", dir="/tmp")
        cls.root = Path(cls.temp.name)
        compiler = os.environ.get("CC") or shutil.which("clang") or shutil.which("cc")
        if not compiler:
            raise RuntimeError("C compiler required")
        cls.compiler = compiler
        common = [compiler, "-std=c99", "-Wall", "-Wextra", "-Werror"]
        cls.flags = (["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
                     if MODE == "sanitize" else ["-O2"])
        cls.reader = cls.root / "reader"
        cls.reader.write_text("#!" + sys.executable + "\n" + '''import json,os,signal,sys,time
mode=sys.argv[1]
if mode=='bytes':
    os.write(1,bytes(range(256))*int(sys.argv[2]))
elif mode=='count':
    os.write(1,b'X'*int(sys.argv[2]))
elif mode=='stderr':
    os.write(2,b'E'*int(sys.argv[2]))
elif mode=='fail':
    os.write(1,b'partial');os.write(2,b'failure');sys.exit(7)
elif mode=='signal':
    os.kill(os.getpid(),signal.SIGKILL)
elif mode=='sleep':
    time.sleep(3)
elif mode=='stdin':
    os.write(1,sys.stdin.buffer.read()+b'EOF')
elif mode=='fd':
    st=os.fstat(int(os.environ['OWNER_TRIAL_LEASE_FD']))
    os.write(1,json.dumps({'ino':st.st_ino,'size':st.st_size,'run':os.environ['OWNER_TRIAL_LEASE_RUN']}).encode())
elif mode=='descendant':
    if os.fork()==0:
        time.sleep(.25);open(sys.argv[2],'w').write('escaped');os._exit(0)
    open(sys.argv[3],'w').write('started')
    time.sleep(3)
elif mode=='close-pipes':
    os.close(1);os.close(2);time.sleep(3)
elif mode=='argv':
    os.write(1,json.dumps(sys.argv[2:]).encode())
else:
    sys.exit(2)
''')
        cls.reader.chmod(0o700)
        cls.busybox = cls.root / "busybox"
        cls.busybox.write_text("#!" + sys.executable + "\n" + '''import hashlib,os,sys
name=sys.argv[1]
if name=='cat':
    for p in sys.argv[2:]:os.write(1,open(p,'rb').read())
elif name=='sha256sum':
    for p in sys.argv[2:]:os.write(1,(hashlib.sha256(open(p,'rb').read()).hexdigest()+'  '+p+'\\n').encode())
elif name=='readlink':
    os.write(1,(os.readlink(sys.argv[2])+'\\n').encode())
else:sys.exit(2)
''')
        cls.busybox.chmod(0o700)
        cls.binary = cls.root / "worker"
        cls.short_binary = cls.root / "short-worker"
        cls.production = cls.root / "production-not-run"
        for name, binary, extra in (
            ("rehearsal", cls.binary, ["-DHELD_READ_REHEARSAL", '-DHELD_READ_BUSYBOX="'+str(cls.busybox)+'"']),
            ("short-rehearsal", cls.short_binary, ["-DHELD_READ_REHEARSAL", "-DHELD_READ_REHEARSAL_SESSION_MS=500"]),
            ("production-compile-only", cls.production, []),
        ):
            command = [*common, *cls.flags, *extra, str(SOURCE), "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True, timeout=30)
            if result.returncode:
                raise RuntimeError(name + ": " + result.stdout + result.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def launch(self, *, run=RUN, receipt=RECEIPT, writable=False, short=False, hello=True):
        fixture = self.root / ("receipt-" + os.urandom(6).hex())
        fixture.write_bytes(receipt)
        fd = os.open(fixture, os.O_RDWR if writable else os.O_RDONLY)
        env = dict(os.environ, MG186_REHEARSAL_FD=str(fd), ASAN_OPTIONS="abort_on_error=1",
                   UBSAN_OPTIONS="halt_on_error=1")
        try:
            proc = subprocess.Popen([str(self.short_binary if short else self.binary), run],
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                pass_fds=(fd,), env=env, bufsize=0)
        finally:
            os.close(fd)
        proc.fixture = fixture
        self.addCleanup(self.stop, proc)
        if hello:
            self.assertEqual(exact(proc.stdout, len(HELLO)), HELLO)
        return proc

    @staticmethod
    def stop(proc):
        if proc.stdin:
            proc.stdin.close(); proc.stdin = None
        if proc.poll() is None:
            try:
                proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                proc.kill(); proc.wait(timeout=2)
        for stream in (proc.stdout, proc.stderr):
            if stream:
                stream.close()

    def command(self, proc, *args, cap=65536, timeout=1000):
        proc.stdin.write(frame([str(self.reader), *args], cap, timeout))
        return reply(proc)

    def terminal(self, proc):
        self.assertNotEqual(proc.wait(timeout=2), 0)
        self.assertEqual(proc.stdout.read(), b"")
        self.assertEqual(proc.stderr.read(), b"")

    def test_startup_rejects_wrong_receipt_run_and_access_mode(self):
        for changes in ({"run": "A"*32}, {"run": "a"*31}, {"receipt": RECEIPT+b"x"},
                        {"receipt": RECEIPT[:-1]}, {"receipt": RECEIPT.replace(b"mtk_mod", b"fake_mod")},
                        {"receipt": b"x"*200}, {"writable": True}):
            with self.subTest(changes=changes):
                proc = self.launch(hello=False, **changes)
                self.assertEqual(proc.wait(timeout=2), 2)
                self.assertEqual(proc.stdout.read(), b"")
                self.assertEqual(proc.stderr.read(), b"")

    def test_binary_output_exact_and_clean_eof(self):
        proc = self.launch()
        self.assertEqual(self.command(proc, "bytes", "256"), (0, bytes(range(256))*256, b""))
        self.assertEqual(self.command(proc, "count", "0", cap=0), (0,b"",b""))
        proc.stdin.close(); proc.stdin = None
        self.assertEqual(proc.wait(timeout=2), 0)
        self.assertEqual(proc.stderr.read(), b"")

    def test_ordinary_descriptor_inherited_and_stdin_detached(self):
        proc = self.launch()
        status, data, error = self.command(proc, "fd")
        self.assertEqual((status,error), (0,b""))
        self.assertEqual(json.loads(data), {"ino": proc.fixture.stat().st_ino,
                         "size": len(RECEIPT), "run": RUN})
        self.assertEqual(self.command(proc, "stdin"), (0,b"EOF",b""))

    def test_partial_request_and_no_shell_interpolation(self):
        proc = self.launch()
        request = frame([str(self.reader), "argv", "$(no-command)", "a b", "x;y", "'quoted'"])
        for offset in range(0,len(request),7):
            proc.stdin.write(request[offset:offset+7])
        status,data,error = reply(proc)
        self.assertEqual((status,error),(0,b""))
        self.assertEqual(json.loads(data), ["$(no-command)", "a b", "x;y", "'quoted'"])

    def test_known_applets_map_to_explicit_busybox(self):
        proc = self.launch()
        for argv in (["cat",str(proc.fixture)], ["sha256sum",str(proc.fixture)]):
            proc.stdin.write(frame(argv))
            status,data,error = reply(proc)
            self.assertEqual((status,error),(0,b""))
            self.assertIn(RECEIPT if argv[0]=="cat" else hashlib.sha256(RECEIPT).hexdigest().encode(),data)
        link=self.root/("link-"+os.urandom(6).hex());link.symlink_to(proc.fixture)
        proc.stdin.write(frame(["readlink",str(link)]))
        self.assertEqual(reply(proc),(0,os.fsencode(proc.fixture)+b"\n",b""))

    def test_54_commands_keep_lease_and_heartbeats_do_not_consume_slots(self):
        proc = self.launch()
        for _ in range(54):
            proc.stdin.write(struct.pack("!III",0,0,1000))
            self.assertEqual(reply(proc),(0,b"",b""))
            self.assertEqual(self.command(proc,"count","0"),(0,b"",b""))
        self.assertIsNone(proc.poll())
        proc.stdin.write(struct.pack("!III",0,0,1000))
        self.assertEqual(reply(proc),(0,b"",b""))
        self.assertEqual(self.command(proc,"count","0"),(1,b"",b""))
        self.terminal(proc)

    def test_child_exit_signal_and_stderr_are_terminal(self):
        for mode,expected in (("fail",(2,b"partial",b"failure")),
                              ("signal",(2,b"",b"")),("stderr",(2,b"",b"E"))):
            proc=self.launch()
            self.assertEqual(self.command(proc,mode,"1"),expected)
            self.terminal(proc)

    def test_stdout_and_stderr_caps(self):
        for argv,cap,expected in ((["count","17"],16,(4,b"X"*16,b"")),
                                  (["count","1"],0,(4,b"",b"")),
                                  (["stderr","4097"],8,(4,b"",b"E"*4096)),
                                  (["count","131073"],131072,(4,b"X"*131072,b""))):
            proc=self.launch()
            self.assertEqual(self.command(proc,*argv,cap=cap),expected)
            self.terminal(proc)

    def test_child_timeout_and_closed_pipe_child_are_bounded(self):
        for mode in ("sleep","close-pipes"):
            proc=self.launch();start=time.monotonic()
            self.assertEqual(self.command(proc,mode,timeout=100),(3,b"",b""))
            self.terminal(proc)
            self.assertLess(time.monotonic()-start,1)

    def test_group_cleanup_on_timeout(self):
        proc=self.launch()
        delayed=self.root/("delayed-"+os.urandom(6).hex())
        started=self.root/("started-"+os.urandom(6).hex())
        self.assertEqual(self.command(proc,"descendant",str(delayed),str(started),timeout=150),(3,b"",b""))
        self.terminal(proc)
        self.assertTrue(started.exists())
        time.sleep(.3)
        self.assertFalse(delayed.exists())

    def test_malformed_headers_and_arguments_never_execute(self):
        bad=[struct.pack("!III",8193,1,1000),struct.pack("!III",1,131073,1000),
             struct.pack("!III",1,1,0),struct.pack("!III",1,1,10001),
             struct.pack("!III",0,1,1000),
             frame(["/bin/sh","-c","exit 0"]),frame(["/tmp//reader"]),
             frame(["/tmp/a/../reader"]),frame(["/tmp/reader/"]),
             frame(["/tmp/reader\n"]),frame(["/tmp/reader",""]),
             frame(["/tmp/reader"]+["a"]*20),struct.pack("!III",2,1,1000)+b"ab"]
        for request in bad:
            with self.subTest(request=request[:80]):
                proc=self.launch();proc.stdin.write(request)
                self.assertEqual(reply(proc),(1,b"",b""));self.terminal(proc)

    def test_partial_header_eof_and_partial_body_eof(self):
        proc=self.launch();proc.stdin.write(b"\0\0");proc.stdin.close();proc.stdin=None
        self.terminal(proc)
        proc=self.launch();proc.stdin.write(struct.pack("!III",20,10,1000)+b"abc")
        proc.stdin.close();proc.stdin=None
        self.assertEqual(reply(proc),(1,b"",b""));self.terminal(proc)

    def test_partial_body_uses_request_timeout(self):
        proc=self.launch();start=time.monotonic()
        proc.stdin.write(struct.pack("!III",20,10,50)+b"abc")
        self.assertEqual(reply(proc),(3,b"",b""));self.terminal(proc)
        self.assertLess(time.monotonic()-start,1)

    def test_sigterm_stops_the_active_process_group(self):
        proc=self.launch()
        delayed=self.root/("delayed-"+os.urandom(6).hex())
        started=self.root/("started-"+os.urandom(6).hex())
        proc.stdin.write(frame([str(self.reader),"descendant",str(delayed),str(started)],timeout=2000))
        deadline=time.monotonic()+1
        while not started.exists() and time.monotonic()<deadline:time.sleep(.005)
        self.assertTrue(started.exists());proc.send_signal(signal.SIGTERM)
        self.terminal(proc);time.sleep(.3);self.assertFalse(delayed.exists())

    def test_global_deadline_covers_idle_and_running_child(self):
        proc=self.launch(short=True)
        self.terminal(proc)
        proc=self.launch(short=True);start=time.monotonic()
        proc.stdin.write(frame([str(self.reader),"sleep"],timeout=10000))
        self.terminal(proc)
        self.assertLess(time.monotonic()-start,1.5)

    def test_response_backpressure_has_global_deadline(self):
        proc=self.launch(short=True)
        proc.stdin.write(frame([str(self.reader),"count","131072"],cap=131072))
        self.assertNotEqual(proc.wait(timeout=2),0)
        partial=proc.stdout.read()
        self.assertLess(len(partial),131072+12)
        self.assertEqual(proc.stderr.read(),b"")

    def test_real_host_adapter_against_compiled_worker(self):
        import held_reader as H
        fixture=self.root/("adapter-receipt-"+os.urandom(6).hex())
        fixture.write_bytes(RECEIPT)
        fd=os.open(fixture,os.O_RDONLY)
        original_popen=subprocess.Popen
        def launch(*args,**kwargs):
            kwargs.update(pass_fds=(fd,),env=dict(os.environ,MG186_REHEARSAL_FD=str(fd),
                ASAN_OPTIONS="abort_on_error=1",UBSAN_OPTIONS="halt_on_error=1"))
            return original_popen(*args,**kwargs)
        try:
            with mock.patch.object(H.subprocess,"Popen",side_effect=launch):
                reader=H.HeldReader([str(self.binary),RUN],RUN,rehearsal=True)
        finally:
            os.close(fd)
        self.addCleanup(reader.close)
        self.assertEqual(reader.run([str(self.reader),"bytes","2"],max_bytes=512,timeout=2),bytes(range(256))*2)
        self.assertEqual(reader.run([str(self.reader),"count","0"],max_bytes=0,timeout=2),b"")
        reader.heartbeat()
        self.assertFalse(reader.failed)
        with self.assertRaisesRegex(ValueError,"status 2"):
            reader.run([str(self.reader),"fail"],max_bytes=32,timeout=2)
        self.assertTrue(reader.failed);self.assertTrue(reader.closed)
        with self.assertRaises(ValueError):reader.heartbeat()


def main():
    global MODE
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode",choices=("sanitize","optimized"),default="sanitize")
    parser.add_argument("--output",type=Path)
    args=parser.parse_args();MODE=args.mode
    if args.output and (args.output.exists() or args.output.is_symlink()):parser.error("Output exists")
    suite=unittest.defaultTestLoader.loadTestsFromTestCase(WorkerTests)
    result=unittest.TextTestRunner(verbosity=2).run(suite)
    if not result.wasSuccessful():return 1
    report={"schema":"mg186-held-read-worker-host-tests-v1","result":"PASS","mode":MODE,
            "groups":result.testsRun,"compiler":WorkerTests.compiler,"flags":WorkerTests.flags,
            "sources":{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in (SOURCE,Path(__file__))},
            "production_acquisition":"compiled only, never executed",
            "rehearsal":"regular receipt FD, distinct handshake, local fixture readers and BusyBox substitute",
            "limits":["No actual misc device, module loading/unloading, SSH, TV or hardware IO",
                      "Process-group tests do not prove uninterruptible or escaping tasks terminated",
                      "No reader file pinning, hardware quiescence or handoff proof"]}
    if args.output:
        with args.output.open("x") as out:json.dump(report,out,indent=2);out.write("\n")
    return 0


if __name__=="__main__":
    sys.exit(main())
