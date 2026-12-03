#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Validate SHA/bundle identity and, on Linux, real sealed memfd behavior.

Only generated benign static ELF fixtures are executed. No production reader,
device, TV, SSH or VM is accessed. Non-Linux requires --hash-only for local hash
checks; the default explicitly reports LINUX_REQUIRED instead of passing.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

LIMIT = 4 * 1024 * 1024
ROLES = ("cached", "uncached", "metadata", "registers")
HARNESS = r'''
#include "sealed_readers.c"
#include <assert.h>
#include <sys/stat.h>
#ifdef __linux__
#include <sys/mman.h>
#include <dirent.h>
#endif

static int hash_file(const char *path)
{
    FILE *file=fopen(path,"rb");
    unsigned char *data;
    long length;
    char hex[65];
    assert(file && !fseek(file,0,SEEK_END));
    length=ftell(file); assert(length>=0 && length<=4*1024*1024);
    assert(!fseek(file,0,SEEK_SET)); data=malloc(length?(size_t)length:1); assert(data);
    assert(fread(data,1,(size_t)length,file)==(size_t)length && !fclose(file));
    sha256_hex(data,(size_t)length,hex); free(data); puts(hex); return 0;
}
static int metadata_bundle(char **argv)
{
    struct sealed_reader rows[4];
    char hex[65]; unsigned int i;
    memset(rows,0,sizeof(rows));
    for(i=0;i<4;++i) {
        if(strlen(argv[2+2*i])>192 || strlen(argv[3+2*i])>64) return 5;
        rows[i].fd=123; rows[i].bytes=1;
        strcpy(rows[i].path,argv[2+2*i]); strcpy(rows[i].sha256,argv[3+2*i]);
    }
    if(sealed_readers_bundle(rows,hex)) return 5;
    puts(hex); return 0;
}
#ifdef __linux__
static int fd_count(void)
{
    DIR *directory=opendir("/proc/self/fd"); struct dirent *entry; int count=0;
    assert(directory);
    while((entry=readdir(directory))) if(strcmp(entry->d_name,".") && strcmp(entry->d_name,"..")) ++count;
    assert(!closedir(directory)); return count;
}
static int acquire(struct sealed_reader *row,const char *path,const char *pin,int before)
{
    if(!sealed_reader_open(row,path,pin)) return 0;
    assert(row->fd==-1 && !row->bytes && !row->path[0] && !row->sha256[0]);
    assert(fd_count()==before); printf("REJECT errno=%d fd=-1\n",errno); return -1;
}
static void seal_checks(const struct sealed_reader *row)
{
    struct stat st; void *mapping;
    assert(!fstat(row->fd,&st) && (st.st_mode&07777)==0700 && (size_t)st.st_size==row->bytes);
    assert(!(fcntl(row->fd,F_GETFD)&FD_CLOEXEC) && fcntl(row->fd,F_GET_SEALS)==15);
    errno=0; assert(pwrite(row->fd,"X",1,0)==-1 && errno==EPERM);
    errno=0; assert(ftruncate(row->fd,(off_t)row->bytes+1)==-1 && errno==EPERM);
    errno=0; assert(ftruncate(row->fd,(off_t)row->bytes-1)==-1 && errno==EPERM);
    errno=0; mapping=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,row->fd,0);
    assert(mapping==MAP_FAILED && errno==EPERM);
    errno=0; assert(fcntl(row->fd,F_ADD_SEALS,1)==-1 && errno==EPERM);
}
static int inspect(const char *mode,char **argv)
{
    struct sealed_reader row; int before=fd_count();
    if(acquire(&row,argv[2],argv[3],before)) return 5;
    seal_checks(&row);
    if(!strcmp(mode,"dump")) {
        unsigned char *data=malloc(row.bytes); assert(data && !read_exact_at(row.fd,data,row.bytes));
        assert(fwrite(data,1,row.bytes,stdout)==row.bytes && !fflush(stdout)); free(data);
    } else if(!strcmp(mode,"replace-exec")) {
        char executable[64]; char *arguments[]={"sealed-benign-fixture",NULL};
        char *environment[]={"PATH=/bin:/usr/bin",NULL};
        assert(!rename(argv[4],argv[2]));
        assert(snprintf(executable,sizeof(executable),"/proc/self/fd/%d",row.fd)>0);
        execve(executable,arguments,environment); perror("benign fixture exec"); return 6;
    } else printf("{\"bytes\":%zu,\"seals\":%d,\"cloexec\":false,\"mode\":448,\"sha256\":\"%s\",\"blocked_mutations\":5}\n",row.bytes,fcntl(row.fd,F_GET_SEALS),row.sha256);
    sealed_reader_close(&row); assert(row.fd==-1 && !row.bytes && !row.path[0] && !row.sha256[0]);
    sealed_reader_close(&row); assert(fd_count()==before); return 0;
}
static int actual_bundle(char **argv)
{
    struct sealed_reader rows[4]; char hex[65]; unsigned int i; int result=5, before=fd_count();
    memset(rows,0,sizeof(rows)); for(i=0;i<4;++i) rows[i].fd=-1;
    for(i=0;i<4;++i) if(sealed_reader_open(&rows[i],argv[2+2*i],argv[3+2*i])) goto done;
    if(sealed_readers_bundle(rows,hex)) goto done;
    puts(hex); result=0;
done:
    for(i=0;i<4;++i) sealed_reader_close(&rows[i]);
    assert(fd_count()==before); return result;
}
#endif
int main(int argc,char **argv)
{
    if(argc==3 && !strcmp(argv[1],"hash")) return hash_file(argv[2]);
    if(argc==10 && !strcmp(argv[1],"bundle-meta")) return metadata_bundle(argv);
#ifdef __linux__
    if(argc==10 && !strcmp(argv[1],"bundle")) return actual_bundle(argv);
    if(argc==4 && (!strcmp(argv[1],"open") || !strcmp(argv[1],"dump"))) return inspect(argv[1],argv);
    if(argc==5 && !strcmp(argv[1],"replace-exec")) return inspect(argv[1],argv);
#else
    if(argc==2 && !strcmp(argv[1],"unsupported")) {
        struct sealed_reader row; assert(sealed_reader_open(&row,"/tmp/x","x")==-1 && errno==ENOSYS && row.fd==-1);
        puts("ENOSYS"); return 0;
    }
#endif
    return 2;
}
'''


def digest(data):
    return hashlib.sha256(data).hexdigest()


def arm_fixture():
    ident = b"\x7fELF\x01\x01\x01" + bytes(9)
    header = struct.pack("<16sHHIIIIIHHHHHH", ident, 2, 40, 1, 0x10054, 52, 0,
                         0x05000000, 52, 32, 1, 0, 0, 0)
    load = struct.pack("<IIIIIIII", 1, 0, 0x10000, 0, 128, 128, 5, 4096)
    return (header + load).ljust(128, b"\0")


def bundle_digest(paths, pins):
    text = "profile=mg186-sealed-readers-v1\n"
    text += "".join(f"{role}={path} {pin}\n" for role, path, pin in zip(ROLES, paths, pins))
    return digest(text.encode("ascii"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("sanitize", "optimized"), default="sanitize")
    parser.add_argument("--hash-only", action="store_true", help="Only hash/bundle checks; no memfd/execution claims")
    parser.add_argument("--output", type=Path, help="Optional new JSON evidence file; never overwritten")
    args = parser.parse_args()
    if args.output and (args.output.exists() or args.output.is_symlink()):
        parser.error("Output already exists")
    here = Path(__file__).resolve().parent
    sources = [here / name for name in ("sealed_readers.c", "sealed_readers.h", "test_sealed_readers.py")]
    result = {"schema": "mg186-sealed-readers-tests-v1", "mode": args.mode,
              "platform": sys.platform, "hardware_access": False,
              "sources": {p.name: {"bytes": p.stat().st_size, "sha256": digest(p.read_bytes())} for p in sources}}
    if sys.platform != "linux" and not args.hash_only:
        result.update(result="LINUX_REQUIRED", limits=["Real memfd seal/exec tests were not run on this platform"])
        print("LINUX_REQUIRED: real seal/exec checks require Linux; --hash-only permits separate local hash checks.")
    else:
        compiler = os.environ.get("CC") or shutil.which("clang") or shutil.which("cc")
        if not compiler:
            parser.error("A C compiler is required")
        common = ["-std=c99", "-Wall", "-Wextra", "-Werror"]
        flags = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"] \
            if args.mode == "sanitize" else ["-O2"]
        counts = {"hash_vectors": 0, "bundle_metadata": 0, "linux_process_cases": 0}
        environment = dict(os.environ, ASAN_OPTIONS="abort_on_error=1", UBSAN_OPTIONS="halt_on_error=1")
        with tempfile.TemporaryDirectory(prefix="sealed-readers-test-", dir="/tmp") as temp:
            work = Path(temp)
            harness = work / "harness.c"
            harness.write_text(HARNESS)
            helper = work / "helper"
            subprocess.run([compiler, *common, *flags, "-I", str(here), str(harness), "-o", str(helper)],
                           check=True, capture_output=True, timeout=40)

            def invoke(*argv, expected=0):
                run = subprocess.run([str(helper), *map(str, argv)], capture_output=True, timeout=15, env=environment)
                if run.returncode != expected or run.stderr:
                    raise AssertionError((argv, run.returncode, run.stdout[:300], run.stderr[:300]))
                return run.stdout

            pattern = bytes((i * 73 + 19) & 255 for i in range(256))
            lengths = (0, 1, 2, 7, 31, 32, 33, 54, 55, 56, 57, 63, 64, 65, 119, 120, 121,
                       127, 128, 129, 255, 256, 257, 511, 512, 513, 1023, 1024, 1025,
                       4095, 4096, 4097, 65535, 65536, 65537, LIMIT - 1, LIMIT)
            hash_path = work / "hash-input"
            for length in lengths:
                data = (pattern * ((length + 255) // 256))[:length]
                hash_path.write_bytes(data)
                assert invoke("hash", hash_path) == (digest(data) + "\n").encode()
                counts["hash_vectors"] += 1
            for data in (b"abc", b"a" * 1000000):
                hash_path.write_bytes(data)
                assert invoke("hash", hash_path) == (digest(data) + "\n").encode()
                counts["hash_vectors"] += 1
            paths = [str(work / role) for role in ROLES]
            pins = [digest(role.encode()) for role in ROLES]
            pairs = [part for pair in zip(paths, pins) for part in pair]
            assert invoke("bundle-meta", *pairs) == (bundle_digest(paths, pins) + "\n").encode()
            counts["bundle_metadata"] += 1
            long_paths = ["/tmp/" + str(i) + "x" * 186 for i in range(4)]
            long_pairs = [part for pair in zip(long_paths, pins) for part in pair]
            assert invoke("bundle-meta", *long_pairs) == (bundle_digest(long_paths, pins) + "\n").encode()
            counts["bundle_metadata"] += 1
            for changed in ([paths[0], paths[0], paths[2], paths[3]],
                            [paths[0] + "/../bad", *paths[1:]]):
                bad_pairs = [part for pair in zip(changed, pins) for part in pair]
                invoke("bundle-meta", *bad_pairs, expected=5)
                counts["bundle_metadata"] += 1
            reversed_paths, reversed_pins = paths[::-1], pins[::-1]
            reverse_pairs = [part for pair in zip(reversed_paths, reversed_pins) for part in pair]
            assert invoke("bundle-meta", *reverse_pairs) == (bundle_digest(reversed_paths, reversed_pins) + "\n").encode()
            assert bundle_digest(reversed_paths, reversed_pins) != bundle_digest(paths, pins)
            counts["bundle_metadata"] += 1
            if sys.platform != "linux":
                assert invoke("unsupported") == b"ENOSYS\n"
            if not args.hash_only:
                fixture = arm_fixture()
                candidate = work / "candidate"

                def accept(data):
                    candidate.write_bytes(data)
                    report = json.loads(invoke("open", candidate, digest(data)))
                    assert report == {"bytes": len(data), "seals": 15, "cloexec": False,
                                      "mode": 448, "sha256": digest(data), "blocked_mutations": 5}
                    assert invoke("dump", candidate, digest(data)) == data
                    counts["linux_process_cases"] += 1

                def reject(data):
                    candidate.write_bytes(data)
                    output = invoke("open", candidate, digest(data), expected=5)
                    assert b"fd=-1" in output
                    counts["linux_process_cases"] += 1

                accept(fixture)
                accept(fixture + bytes(LIMIT - len(fixture)))
                for data in (b"", b"not ELF", fixture[:51], fixture[:100], fixture + bytes(LIMIT + 1 - len(fixture))):
                    reject(data)
                mutations = [(4, "B", 0), (5, "B", 2), (6, "B", 0), (16, "H", 3),
                             (18, "H", 62), (20, "I", 0), (24, "I", 0x20000),
                             (28, "I", 0xfffffff0), (40, "H", 51), (42, "H", 31),
                             (44, "H", 0), (44, "H", 129), (52, "I", 2), (52, "I", 3),
                             (52, "I", 0), (56, "I", 127), (60, "I", 0xfffffff0),
                             (68, "I", 129), (72, "I", 127), (72, "I", 16 * 1024 * 1024 + 1),
                             (76, "I", 4), (76, "I", 8), (80, "I", 3)]
                for offset, format_code, value in mutations:
                    data = bytearray(fixture)
                    struct.pack_into("<" + format_code, data, offset, value)
                    reject(data)
                candidate.write_bytes(fixture)
                for pin in ("0" * 64, digest(fixture).upper(), digest(fixture)[:-1], "g" * 64):
                    invoke("open", candidate, pin, expected=5)
                    counts["linux_process_cases"] += 1
                for path in (str(work) + "//candidate", str(work) + "/./candidate",
                             str(work) + "/../candidate", str(candidate) + "/", "/tmp/" + "x" * 188):
                    invoke("open", path, digest(fixture), expected=5)
                    counts["linux_process_cases"] += 1
                linked = work / "linked"
                linked.symlink_to(candidate)
                fifo = work / "fifo"
                os.mkfifo(fifo)
                for path in (linked, fifo, work):
                    invoke("open", path, digest(fixture), expected=5)
                    counts["linux_process_cases"] += 1
                bundle_paths = [work / role for role in ROLES]
                for path in bundle_paths:
                    path.write_bytes(fixture)
                bundle_pins = [digest(fixture)] * 4
                bundle_pairs = [part for pair in zip(bundle_paths, bundle_pins) for part in pair]
                assert invoke("bundle", *bundle_pairs) == (bundle_digest(bundle_paths, bundle_pins) + "\n").encode()
                counts["linux_process_cases"] += 1
                duplicate_pairs = [part for pair in zip([bundle_paths[0]] * 4, bundle_pins) for part in pair]
                invoke("bundle", *duplicate_pairs, expected=5)
                counts["linux_process_cases"] += 1
                original, replacement = work / "original", work / "replacement"
                for binary, marker, code in ((original, "SEALED_ORIGINAL", 17), (replacement, "REPLACEMENT", 23)):
                    source = binary.with_suffix(".c")
                    source.write_text(f'#include <stdio.h>\nint main(void) {{ puts("{marker}"); return {code}; }}\n')
                    subprocess.run([compiler, "-std=c99", "-Os", "-static", "-fno-pie", "-no-pie",
                                    str(source), "-o", str(binary)], check=True, capture_output=True, timeout=40)
                original_data = original.read_bytes()
                accept(original_data)
                assert invoke("replace-exec", original, digest(original_data), replacement,
                              expected=17) == b"SEALED_ORIGINAL\n"
                assert original.read_bytes() != original_data
                counts["linux_process_cases"] += 1
        result.update(result="PASS_HASH_ONLY" if args.hash_only else "PASS_LINUX_SEALED_READERS",
                      compiler=compiler, flags=common + flags, counts=counts,
                      compiler_version=subprocess.run([compiler, "--version"], check=True, capture_output=True,
                                                      text=True, timeout=10).stdout.strip(),
                      limits=["Only generated benign fixtures executed; no production reader or device access",
                              "Does not prove target-TV syscall availability or kernel/module lifetimes"])
        print(result["result"] + ": " + json.dumps(counts, sort_keys=True))
    if args.output:
        with args.output.open("x") as stream:
            json.dump(result, stream, indent=2, sort_keys=True)
            stream.write("\n")


if __name__ == "__main__":
    main()
