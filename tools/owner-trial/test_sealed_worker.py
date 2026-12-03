#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Linux process integration for the sealed-copy worker and real host adapter.

Uses separately compiled static benign ELF fixtures and an ordinary regular-file
keeper receipt. It never executes the production memory readers or contacts a TV.
Linux memfd/seal behavior belongs to the test kernel, not the archived TV kernel.
"""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import platform
import selectors
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

HERE = Path(__file__).resolve().parent
RUN = "0123456789abcdef"*2
ROLES = ("cached", "uncached", "metadata", "registers")
RECEIPT = ("profile=mg186-mute-modules-v1\nrun="+RUN+
           "\ntargets=ram_log_probe,mtk_mod\n").encode()
MODE = "sanitize"
FIXTURE = r'''
#define _GNU_SOURCE
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifndef ROLE
#error fixture role required
#endif
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"fixture check failed: %s line %d\n",#x,__LINE__); return 20; } } while (0)
int main(int argc,char **argv)
{
    const char *mode=argc>1?argv[1]:"identify";
    const char *run=getenv("OWNER_TRIAL_LEASE_RUN");
    const char *lease_text=getenv("OWNER_TRIAL_LEASE_FD");
    struct stat lease,st;
    char receipt[161],expected[160];
    int lease_fd,fd,flags,count=0,denied=0,cow=0,seen_self=0,exefd;
    struct stat self;
    if (!strcmp(mode,"exit")) return 7;
    if (!strcmp(mode,"stderr")) { fputs("fixture stderr",stderr); return 0; }
    if (!strcmp(mode,"sleep")) { struct timespec t={3,0}; (void)nanosleep(&t,NULL); return 0; }
    if (!strcmp(mode,"large")) { char data[1024]; memset(data,'X',sizeof(data)); return write(1,data,sizeof(data))<0?9:0; }
    if (strcmp(mode,"identify")) return 8;
    CHECK(run && lease_text);
    lease_fd=atoi(lease_text);
    CHECK(lease_fd>=3 && !fstat(lease_fd,&lease) && S_ISREG(lease.st_mode));
    CHECK((fcntl(lease_fd,F_GETFL)&O_ACCMODE)==O_RDONLY);
    flags=snprintf(expected,sizeof(expected),"profile=mg186-mute-modules-v1\nrun=%s\ntargets=ram_log_probe,mtk_mod\n",run);
    CHECK(flags>0 && flags<(int)sizeof(expected));
    CHECK(pread(lease_fd,receipt,sizeof(receipt),0)==flags && !memcmp(receipt,expected,(size_t)flags));
    exefd=open("/proc/self/exe",O_RDONLY);
    CHECK(exefd>=0 && !fstat(exefd,&self));
    close(exefd);
    for (fd=3;fd<1024;++fd) {
        void *mapped;
        unsigned char before,after;
        int seals=fcntl(fd,F_GET_SEALS);
        if (seals<0) continue;
        CHECK(seals==15 && !fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size>1);
        CHECK((fcntl(fd,F_GETFL)&O_ACCMODE)==O_RDWR);
        CHECK(!(fcntl(fd,F_GETFD)&FD_CLOEXEC));
        ++count;
        if (st.st_dev==self.st_dev && st.st_ino==self.st_ino) ++seen_self;
        errno=0; CHECK(pwrite(fd,"x",1,0)==-1 && errno==EPERM); ++denied;
        errno=0; CHECK(ftruncate(fd,st.st_size-1)==-1 && errno==EPERM); ++denied;
        errno=0; CHECK(ftruncate(fd,st.st_size+1)==-1 && errno==EPERM); ++denied;
        errno=0; mapped=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
        CHECK(mapped==MAP_FAILED && errno==EPERM); ++denied;
        errno=0; CHECK(fcntl(fd,F_ADD_SEALS,0)==-1 && errno==EPERM); ++denied;
        CHECK(pread(fd,&before,1,0)==1);
        mapped=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);
        CHECK(mapped!=MAP_FAILED);
        *(volatile unsigned char *)mapped=(unsigned char)(before^0xffu);
        CHECK(pread(fd,&after,1,0)==1 && after==before);
        CHECK(!munmap(mapped,4096)); ++cow;
        CHECK(fcntl(fd,F_GET_SEALS)==15);
    }
    CHECK(count==4 && seen_self==1);
    printf("{\"role\":\"%s\",\"run\":\"%s\",\"lease_inode\":%llu,\"lease_size\":%llu,\"sealed_readers\":%d,\"denied_mutations\":%d,\"private_cow_unchanged\":%d,\"self_sealed\":%d}\n",
        ROLE,run,(unsigned long long)lease.st_ino,(unsigned long long)lease.st_size,
        count,denied,cow,seen_self);
    return 0;
}
'''


def sha(data):return hashlib.sha256(data).hexdigest()


def binding_digest(bindings):
    text="profile=mg186-sealed-readers-v1\n"
    for role in ROLES:
        item=bindings[role];text+=role+"="+item["path"]+" "+item["digest"]+"\n"
    return sha(text.encode("ascii"))


def exact(stream,count,timeout=5):
    data=bytearray();deadline=time.monotonic()+timeout
    with selectors.DefaultSelector() as selector:
        selector.register(stream,selectors.EVENT_READ)
        while len(data)<count:
            left=deadline-time.monotonic()
            if left<=0 or not selector.select(left):raise TimeoutError("Local sealed-worker fixture timed out")
            part=os.read(stream.fileno(),count-len(data))
            if not part:raise EOFError(bytes(data))
            data.extend(part)
    return bytes(data)


def frame(argv,cap=65536,timeout=2000):
    body=b"".join(os.fsencode(value)+b"\0" for value in argv)
    return struct.pack("!III",len(body),cap,timeout)+body


def response(proc):
    status,out_n,err_n=struct.unpack("!III",exact(proc.stdout,12))
    if out_n>131072 or err_n>4096:raise ValueError("Invalid response length")
    return status,exact(proc.stdout,out_n),exact(proc.stdout,err_n)


class SealedWorkerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if sys.platform!="linux":raise RuntimeError("Linux is required; no memfd integration checks ran")
        cls.temp=tempfile.TemporaryDirectory(prefix="sealed-worker-",dir="/tmp")
        cls.root=Path(cls.temp.name)
        cls.compiler=os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc")
        if not cls.compiler:raise RuntimeError("A native Linux C compiler with static libc is required")
        common=[cls.compiler,"-std=c11","-Wall","-Wextra","-Werror"]
        cls.flags=(["-O1","-g","-fsanitize=address,undefined","-fno-omit-frame-pointer"]
                   if MODE=="sanitize" else ["-O2"])
        cls.binary=cls.root/"sealed-worker"
        cls.commands=[]
        worker=[*common,*cls.flags,"-DHELD_READ_SEALED","-DHELD_READ_REHEARSAL",
                str(HERE/"held_read_worker.c"),str(HERE/"sealed_readers.c"),"-o",str(cls.binary)]
        cls.build(worker)
        source=cls.root/"fixture.c";source.write_text(FIXTURE)
        cls.fixtures={}
        for role in ROLES:
            path=cls.root/("fixture-"+role)
            command=[*common,"-O2","-static","-fno-pie","-no-pie",'-DROLE="'+role+'"',
                     str(source),"-o",str(path)]
            cls.build(command);cls.fixtures[role]=path
        cls.dynamic=cls.root/"dynamic-fixture"
        cls.build([*common,"-O2","-fno-pie","-no-pie",'-DROLE="dynamic"',str(source),"-o",str(cls.dynamic)])
        cls.fixture_records={name:{"bytes":path.stat().st_size,"sha256":sha(path.read_bytes())}
                             for name,path in cls.fixtures.items()}
        cls.fixture_records["dynamic"]={"bytes":cls.dynamic.stat().st_size,"sha256":sha(cls.dynamic.read_bytes())}
        cls.compiler_version=subprocess.run([cls.compiler,"--version"],check=True,capture_output=True,
                                            text=True,timeout=10).stdout.strip()

    @classmethod
    def build(cls,command):
        result=subprocess.run(command,capture_output=True,text=True,timeout=60)
        if result.returncode:raise RuntimeError(result.stdout+result.stderr)
        cls.commands.append(command)

    @classmethod
    def tearDownClass(cls):cls.temp.cleanup()

    def setUp(self):
        self.case=tempfile.TemporaryDirectory(prefix="case-",dir=self.root)
        self.addCleanup(self.case.cleanup);self.directory=Path(self.case.name)
        self.bindings={}
        for role in ROLES:
            path=self.directory/role;shutil.copyfile(self.fixtures[role],path);path.chmod(0o700)
            self.bindings[role]={"path":str(path),"digest":sha(path.read_bytes())}
        self.receipt=self.directory/"lease";self.receipt.write_bytes(RECEIPT)

    def argv(self,bindings=None):
        bindings=bindings or self.bindings
        return [str(self.binary),RUN]+[value for role in ROLES
            for value in (bindings[role]["path"],bindings[role]["digest"])]

    def launch(self,bindings=None,hello=True):
        bindings=bindings or self.bindings
        fd=os.open(self.receipt,os.O_RDONLY)
        try:
            proc=subprocess.Popen(self.argv(bindings),stdin=subprocess.PIPE,stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,bufsize=0,pass_fds=(fd,),env=dict(os.environ,
                MG186_REHEARSAL_FD=str(fd),ASAN_OPTIONS="abort_on_error=1",UBSAN_OPTIONS="halt_on_error=1"))
        finally:os.close(fd)
        self.addCleanup(self.stop,proc)
        if hello:
            expected=("MG186-HELD-READ-SEALED-REHEARSAL-2 "+RUN+" "+binding_digest(bindings)+"\n").encode()
            self.assertEqual(exact(proc.stdout,len(expected)),expected)
        return proc

    @staticmethod
    def stop(proc):
        if proc.stdin:proc.stdin.close();proc.stdin=None
        if proc.poll() is None:
            try:proc.wait(timeout=2)
            except subprocess.TimeoutExpired:proc.kill();proc.wait(timeout=2)
        for stream in (proc.stdout,proc.stderr):
            if stream:stream.close()

    def terminal(self,proc):
        self.assertNotEqual(proc.wait(timeout=2),0)
        self.assertEqual(proc.stdout.read(),b"");self.assertEqual(proc.stderr.read(),b"")

    def request(self,proc,argv,cap=65536,timeout=2000):
        proc.stdin.write(frame(argv,cap,timeout));return response(proc)

    def verify_identity(self,data,role):
        self.assertEqual(json.loads(data),{"role":role,"run":RUN,
            "lease_inode":self.receipt.stat().st_ino,"lease_size":len(RECEIPT),
            "sealed_readers":4,"denied_mutations":20,"private_cow_unchanged":4,"self_sealed":1})

    def verify_slots(self,proc):
        for role,item in self.bindings.items():
            self.assertEqual(self.request(proc,["sha256sum",item["path"]]),
                             (0,(item["digest"]+"  "+item["path"]+"\n").encode(),b""))
            status,data,error=self.request(proc,[item["path"],"identify"])
            self.assertEqual((status,error),(0,b""));self.verify_identity(data,role)

    def test_all_four_slots_hash_and_execute_sealed_copies_with_keeper(self):
        proc=self.launch();self.verify_slots(proc)
        proc.stdin.write(struct.pack("!III",0,0,1000));self.assertEqual(response(proc),(0,b"",b""))
        self.assertIsNone(proc.poll())

    def test_source_overwrite_replacement_and_unlink_do_not_change_copy(self):
        proc=self.launch()
        Path(self.bindings["cached"]["path"]).write_bytes(b"overwritten source")
        path=Path(self.bindings["uncached"]["path"]);path.rename(path.with_name("renamed-uncached"))
        path.write_bytes(self.fixtures["registers"].read_bytes());path.chmod(0o700)
        Path(self.bindings["metadata"]["path"]).unlink()
        path=Path(self.bindings["registers"]["path"]);path.unlink();path.symlink_to("cached")
        self.verify_slots(proc)

    def test_wrong_initial_pin_at_each_slot_refuses_handshake(self):
        for role in ROLES:
            with self.subTest(role=role):
                bindings=copy.deepcopy(self.bindings);bindings[role]["digest"]="0"*64
                proc=self.launch(bindings,hello=False)
                self.assertEqual(proc.wait(timeout=5),2)
                self.assertEqual(proc.stdout.read(),b"");self.assertEqual(proc.stderr.read(),b"")

    def test_dynamic_elf_and_non_elf_refused_despite_matching_pin(self):
        path=Path(self.bindings["metadata"]["path"])
        for raw in (self.dynamic.read_bytes(),b"not an executable"):
            path.write_bytes(raw);bindings=copy.deepcopy(self.bindings);bindings["metadata"]["digest"]=sha(raw)
            proc=self.launch(bindings,hello=False)
            self.assertEqual(proc.wait(timeout=5),2)
            self.assertEqual(proc.stdout.read(),b"");self.assertEqual(proc.stderr.read(),b"")

    def test_duplicate_source_path_refused_before_handshake(self):
        bindings=copy.deepcopy(self.bindings);bindings["registers"]=dict(bindings["cached"])
        proc=self.launch(bindings,hello=False)
        self.assertEqual(proc.wait(timeout=5),2)
        self.assertEqual(proc.stdout.read(),b"");self.assertEqual(proc.stderr.read(),b"")

    def test_unknown_exec_and_hash_paths_are_terminal(self):
        unlisted=self.directory/"unlisted";shutil.copyfile(self.fixtures["cached"],unlisted);unlisted.chmod(0o700)
        for argv in ([str(unlisted),"identify"],["sha256sum",str(unlisted)],
                     ["sha256sum",self.bindings["cached"]["path"],self.bindings["uncached"]["path"]],
                     ["/proc/self/fd/4"]):
            proc=self.launch();self.assertEqual(self.request(proc,argv),(1,b"",b""));self.terminal(proc)

    def test_hash_response_limit_and_child_failures_are_terminal(self):
        path=self.bindings["cached"]["path"]
        proc=self.launch();self.assertEqual(self.request(proc,["sha256sum",path],cap=1),(4,b"",b""));self.terminal(proc)
        for argv,cap,status in (([path,"exit"],100,2),([path,"stderr"],100,2),([path,"large"],8,4)):
            proc=self.launch();result=self.request(proc,argv,cap=cap)
            self.assertEqual(result[0],status);self.terminal(proc)

    def test_child_timeout_is_bounded_with_sealed_descriptors(self):
        proc=self.launch();start=time.monotonic()
        self.assertEqual(self.request(proc,[self.bindings["cached"]["path"],"sleep"],timeout=50),(3,b"",b""))
        self.terminal(proc);self.assertLess(time.monotonic()-start,1)

    def test_command_budget_still_holds_after_54_hash_queries(self):
        proc=self.launch();path=self.bindings["cached"]["path"]
        expected=(self.bindings["cached"]["digest"]+"  "+path+"\n").encode()
        for _ in range(54):self.assertEqual(self.request(proc,["sha256sum",path]),(0,expected,b""))
        proc.stdin.write(struct.pack("!III",0,0,1000));self.assertEqual(response(proc),(0,b"",b""))
        self.assertIsNone(proc.poll())
        self.assertEqual(self.request(proc,["sha256sum",path]),(1,b"",b""));self.terminal(proc)

    def host(self,bindings=None):
        import held_reader as H
        bindings=bindings or self.bindings
        fd=os.open(self.receipt,os.O_RDONLY);original=subprocess.Popen
        def launch(*args,**kwargs):
            kwargs.update(pass_fds=(fd,),env=dict(os.environ,MG186_REHEARSAL_FD=str(fd),
                ASAN_OPTIONS="abort_on_error=1",UBSAN_OPTIONS="halt_on_error=1"))
            return original(*args,**kwargs)
        try:
            with mock.patch.object(H.subprocess,"Popen",side_effect=launch):
                reader=H.HeldReader(self.argv(),RUN,rehearsal=True,reader_bindings=bindings)
        finally:os.close(fd)
        self.addCleanup(reader.close)
        return reader

    def test_actual_host_adapter_and_worker_bind_all_four_slots(self):
        reader=self.host()
        self.assertEqual(reader.reader_binding_sha256,binding_digest(self.bindings))
        normalized={role:{"path":item["path"],"sha256":item["digest"]} for role,item in self.bindings.items()}
        self.assertEqual(reader.reader_bindings,normalized)
        external=reader.reader_bindings;external["cached"]["sha256"]="0"*64
        self.assertEqual(reader.reader_bindings,normalized)
        for role,item in self.bindings.items():
            expected=(item["digest"]+"  "+item["path"]+"\n").encode()
            self.assertEqual(reader.run(["sha256sum",item["path"]],max_bytes=256,timeout=2),expected)
            data=reader.run([item["path"],"identify"],max_bytes=2048,timeout=2)
            self.verify_identity(data,role)
        reader.heartbeat();self.assertEqual(reader.calls,8);self.assertIsNone(reader.proc.poll())
        with self.assertRaises(ValueError):
            reader.run(["sha256sum","/tmp/unlisted"],max_bytes=256,timeout=2)
        self.assertTrue(reader.failed);self.assertTrue(reader.closed)
        self.assertIsNotNone(reader.proc.poll())

    def test_host_rejects_a_different_expected_bundle(self):
        bindings=copy.deepcopy(self.bindings);bindings["cached"]["digest"]="0"*64
        with self.assertRaises(ValueError):self.host(bindings)


def main():
    global MODE
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode",choices=("sanitize","optimized"),default="sanitize")
    parser.add_argument("--output",type=Path)
    args=parser.parse_args();MODE=args.mode
    if sys.platform!="linux":parser.exit(2,"Linux required: no sealed-worker process tests ran.\n")
    if args.output and (args.output.exists() or args.output.is_symlink()):parser.error("Output already exists")
    suite=unittest.defaultTestLoader.loadTestsFromTestCase(SealedWorkerTests)
    result=unittest.TextTestRunner(verbosity=2).run(suite)
    if not result.wasSuccessful():return 1
    source_paths=[HERE/name for name in ("held_read_worker.c","sealed_readers.c","sealed_readers.h",
                                       "held_reader.py","collect_ram_log.py","test_sealed_worker.py")]
    source_paths.append(HERE.parent/"owner-modules/ram_log_receipt.py")
    report={"schema":"mg186-sealed-worker-linux-tests-v1","result":"PASS","mode":MODE,
        "groups":result.testsRun,"platform":platform.platform(),"machine":platform.machine(),
        "compiler":SealedWorkerTests.compiler,"compiler_version":SealedWorkerTests.compiler_version,
        "worker_flags":SealedWorkerTests.flags,"compile_commands":SealedWorkerTests.commands,
        "sources":{str(p.relative_to(HERE.parents[1])):{"bytes":p.stat().st_size,"sha256":sha(p.read_bytes())}
                   for p in source_paths},"fixture_source_sha256":sha(FIXTURE.encode()),
        "fixture_binaries":SealedWorkerTests.fixture_records,
        "keeper":"regular-file receipt through explicit rehearsal-only branch",
        "scope":"real native Linux worker, memfd/seals/processes and host adapter; only benign static fixtures executed",
        "limits":["Not the archived stock kernel or a running TV; runtime seal and exec behavior belongs to this Linux test host",
                  "No real keeper module, physical allocation, hardware reader execution, SSH, DMA or handoff",
                  "Command budgets and local process tests do not certify remote termination or hardware readiness"],
        "TV_access":False,"launch_ready":False}
    if args.output:
        with args.output.open("x") as out:json.dump(report,out,indent=2);out.write("\n")
    return 0


if __name__=="__main__":sys.exit(main())
