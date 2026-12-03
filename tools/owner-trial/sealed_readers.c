/* SPDX-License-Identifier: MIT
 * Copy a pinned static ELF into an immutable executable memfd. All identity
 * checks use the sealed copy. Original path replacement cannot alter that FD.
 * Does not execute readers, touch devices, or pin driver/module lifetimes.
 */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include "sealed_readers.h"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/stat.h>
#include <sys/syscall.h>
#ifndef MFD_ALLOW_SEALING
#define MFD_ALLOW_SEALING 0x0002u
#endif
#ifndef F_ADD_SEALS
#define F_ADD_SEALS 1033
#define F_GET_SEALS 1034
#endif
/* Audited Linux3.18 values: SEAL=1, SHRINK=2, GROW=4, WRITE=8. */
#define READER_SEALS 0x0f
#endif

/* Adapted from MIT test_aproc_terminal_io_linux.c's compact SHA256.
 * Explicit uint32_t arithmetic; tested against hashlib across block boundaries.
 */
static uint32_t rotate(uint32_t x, unsigned int n)
{ return (x >> n) | (x << (32u - n)); }
static void sha_block(uint32_t h[8], const unsigned char block[64])
{
	static const uint32_t k[64] = {
		0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
		0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
		0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
		0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
		0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
		0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
		0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
		0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
	};
	uint32_t w[64], a=h[0], b=h[1], c=h[2], d=h[3], e=h[4], f=h[5], g=h[6], v=h[7];
	uint32_t s0,s1,t1,t2;
	unsigned int i;
	for (i=0;i<16;++i) w[i]=(uint32_t)block[4*i]<<24 | (uint32_t)block[4*i+1]<<16 |
		(uint32_t)block[4*i+2]<<8 | block[4*i+3];
	for (i=16;i<64;++i) {
		s0=rotate(w[i-15],7)^rotate(w[i-15],18)^(w[i-15]>>3);
		s1=rotate(w[i-2],17)^rotate(w[i-2],19)^(w[i-2]>>10);
		w[i]=w[i-16]+s0+w[i-7]+s1;
	}
	for (i=0;i<64;++i) {
		s1=rotate(e,6)^rotate(e,11)^rotate(e,25);
		t1=v+s1+((e&f)^(~e&g))+k[i]+w[i];
		s0=rotate(a,2)^rotate(a,13)^rotate(a,22);
		t2=s0+((a&b)^(a&c)^(b&c));
		v=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
	}
	h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=v;
}
static void sha256_hex(const void *data, size_t bytes, char hex[65])
{
	static const char digits[] = "0123456789abcdef";
	uint32_t h[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
	const unsigned char *p = data;
	unsigned char tail[128] = {0};
	size_t offset=0, left, extent;
	uint64_t bits=(uint64_t)bytes*8u;
	unsigned int i;
	while (bytes-offset>=64) { sha_block(h,p+offset); offset+=64; }
	left=bytes-offset;
	if (left) memcpy(tail,p+offset,left);
	tail[left]=0x80; extent=left<56?64:128;
	for (i=0;i<8;++i) tail[extent-1-i]=(unsigned char)(bits>>(8*i));
	sha_block(h,tail); if (extent==128) sha_block(h,tail+64);
	for (i=0;i<32;++i) {
		unsigned int byte=(h[i/4]>>(24-8*(i%4)))&255u;
		hex[2*i]=digits[byte>>4]; hex[2*i+1]=digits[byte&15u];
	}
	hex[64]=0;
}

static int valid_path(const char *path)
{
	const char *p, *part;
	size_t length;
	if (!path) return 0;
	length=strnlen(path,193);
	if (length<=5 || length>192 || strncmp(path,"/tmp/",5)) return 0;
	part=path+5;
	for (p=part;;++p) {
		unsigned char c=(unsigned char)*p;
		if (!c || c=='/') {
			size_t n=(size_t)(p-part);
			if (!n || (n==1 && *part=='.') || (n==2 && part[0]=='.' && part[1]=='.')) return 0;
			if (!c) return 1;
			part=p+1;
		} else if (!((c>='a'&&c<='z') || (c>='A'&&c<='Z') ||
			(c>='0'&&c<='9') || c=='_' || c=='-' || c=='.')) return 0;
	}
}
static int valid_hash(const char *hash)
{
	unsigned int i;
	if (!hash || strnlen(hash,65)!=64) return 0;
	for (i=0;i<64;++i) if (!((hash[i]>='0'&&hash[i]<='9') || (hash[i]>='a'&&hash[i]<='f'))) return 0;
	return 1;
}

void sealed_reader_close(struct sealed_reader *row)
{
	int saved=errno;
	if (row) {
		if (row->fd>=0) (void)close(row->fd);
		memset(row,0,sizeof(*row)); row->fd=-1;
	}
	errno=saved;
}

int sealed_readers_bundle(const struct sealed_reader rows[4], char outhex[65])
{
	static const char *const roles[4]={"cached","uncached","metadata","registers"};
	char text[1200];
	size_t used;
	unsigned int i,j;
	if (!outhex) { errno=EINVAL; return -1; }
	outhex[0]=0;
	if (!rows) { errno=EINVAL; return -1; }
	used=(size_t)snprintf(text,sizeof(text),"profile=mg186-sealed-readers-v1\n");
	for (i=0;i<4;++i) {
		int n;
		if (rows[i].fd<0 || !valid_path(rows[i].path) || !valid_hash(rows[i].sha256) ||
		    !rows[i].bytes || rows[i].bytes>SEALED_READER_MAX_BYTES) { errno=EINVAL; return -1; }
		for (j=0;j<i;++j) if (!strcmp(rows[j].path,rows[i].path)) { errno=EINVAL; return -1; }
		n=snprintf(text+used,sizeof(text)-used,"%s=%s %s\n",roles[i],rows[i].path,rows[i].sha256);
		if (n<0 || (size_t)n>=sizeof(text)-used) { errno=EOVERFLOW; return -1; }
		used+=(size_t)n;
	}
	sha256_hex(text,used,outhex); return 0;
}

#ifdef __linux__
static uint16_t le16(const unsigned char *p) { return (uint16_t)((uint16_t)p[0]|(uint16_t)p[1]<<8); }
static uint32_t le32(const unsigned char *p)
{ return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static uint64_t le64(const unsigned char *p) { return (uint64_t)le32(p)|(uint64_t)le32(p+4)<<32; }
static unsigned int native_elf64(void)
{
#if defined(__x86_64__)
	return 62;
#elif defined(__aarch64__)
	return 183;
#elif defined(__riscv) && __riscv_xlen == 64
	return 243;
#else
	return 0;
#endif
}
static int static_elf(const unsigned char *data, size_t bytes)
{
	unsigned int cls, machine, count, stride, header, i, loads=0, entry_ok=0;
	uint64_t table, entry, total=0;
	if (bytes<52 || memcmp(data,"\177ELF",4) || data[5]!=1 || data[6]!=1 ||
	    le16(data+16)!=2 || le32(data+20)!=1) return 0;
	cls=data[4]; machine=le16(data+18);
	if (cls==1 && machine==40) {
		header=52; stride=32; count=le16(data+44); table=le32(data+28); entry=le32(data+24)&~UINT32_C(1);
		if (le16(data+40)!=header || le16(data+42)!=stride) return 0;
	} else if (cls==2 && native_elf64() && machine==native_elf64()) {
		if (bytes<64) return 0;
		header=64; stride=56; count=le16(data+56); table=le64(data+32); entry=le64(data+24);
		if (le16(data+52)!=header || le16(data+54)!=stride) return 0;
	} else return 0;
	if (!count || count>SEALED_READER_MAX_PHDRS || table<header || table>bytes ||
	    (uint64_t)count*stride>bytes-table) return 0;
	for (i=0;i<count;++i) {
		const unsigned char *p=data+(size_t)table+(size_t)i*stride;
		uint32_t type=le32(p), flags;
		uint64_t offset, virtual, file_size, memory_size, alignment;
		if (type==2 || type==3) return 0; /* PT_DYNAMIC / PT_INTERP */
		if (!type) continue;
		if (cls==1) {
			offset=le32(p+4); virtual=le32(p+8); file_size=le32(p+16); memory_size=le32(p+20);
			flags=le32(p+24); alignment=le32(p+28);
		} else {
			flags=le32(p+4); offset=le64(p+8); virtual=le64(p+16); file_size=le64(p+32);
			memory_size=le64(p+40); alignment=le64(p+48);
		}
		if (offset>bytes || file_size>bytes-offset) return 0;
		if (type!=1) continue;
		if (file_size>memory_size || memory_size>SEALED_READER_MAX_LOAD_BYTES-total ||
		    memory_size>UINT64_MAX-virtual || (cls==1 && memory_size>UINT64_C(0x100000000)-virtual) ||
		    (flags&~7u) || (alignment>1 && ((alignment&(alignment-1)) ||
		    (virtual&(alignment-1))!=(offset&(alignment-1))))) return 0;
		total+=memory_size; ++loads;
		if ((flags&1u) && entry>=virtual && entry<virtual+memory_size) entry_ok=1;
	}
	return loads && entry_ok;
}
static int read_exact_at(int fd, unsigned char *data, size_t bytes)
{
	size_t done=0;
	while (done<bytes) {
		ssize_t n=pread(fd,data+done,bytes-done,(off_t)done);
		if (n<0 && errno==EINTR) continue;
		if (n<=0) { if (!n) errno=EIO; return -1; }
		done+=(size_t)n;
	}
	return 0;
}
static int copy_to_fd(int fd, const unsigned char *data, size_t bytes)
{
	size_t done=0;
	while (done<bytes) {
		ssize_t n=write(fd,data+done,bytes-done);
		if (n<0 && errno==EINTR) continue;
		if (n<=0) { if (!n) errno=EIO; return -1; }
		done+=(size_t)n;
	}
	return 0;
}
#endif

int sealed_reader_open(struct sealed_reader *row, const char *path, const char *expected_sha256)
{
	if (!row) { errno=EINVAL; return -1; }
	memset(row,0,sizeof(*row)); row->fd=-1;
#if defined(__linux__) && defined(SYS_memfd_create)
	{
		struct stat st, identity;
		unsigned char *data=NULL, extra;
		char actual[65], descriptor_path[64];
		size_t bytes;
		ssize_t n;
		int probe=-1, source=-1, target=-1, saved, flags;
		if (!valid_path(path) || !valid_hash(expected_sha256)) { errno=EINVAL; return -1; }
		/* O_PATH checks inode type before any device-specific open callback.
		 * Reopen the held regular inode, never resolve the source path again. */
		probe=open(path,O_PATH|O_NOFOLLOW|O_CLOEXEC);
		if (probe<0) return -1;
		if (fstat(probe,&identity)) goto failed;
		if (!S_ISREG(identity.st_mode) || identity.st_size<=0 || (uint64_t)identity.st_size>SEALED_READER_MAX_BYTES) { errno=EINVAL; goto failed; }
		flags=snprintf(descriptor_path,sizeof(descriptor_path),"/proc/self/fd/%d",probe);
		if (flags<0 || (size_t)flags>=sizeof(descriptor_path)) { errno=EOVERFLOW; goto failed; }
		source=open(descriptor_path,O_RDONLY|O_NONBLOCK|O_CLOEXEC);
		if (source<0 || fstat(source,&st)) goto failed;
		if (!S_ISREG(st.st_mode) || st.st_dev!=identity.st_dev || st.st_ino!=identity.st_ino ||
		    st.st_size!=identity.st_size) { errno=EIO; goto failed; }
		flags=close(probe); probe=-1;
		if (flags) goto failed;
		bytes=(size_t)st.st_size; data=malloc(bytes);
		if (!data) goto failed;
		target=(int)syscall(SYS_memfd_create,"owner-sealed-reader",MFD_ALLOW_SEALING);
		if (target<0) goto failed;
		flags=fcntl(target,F_GETFD);
		if (flags<0) goto failed;
		if (flags&FD_CLOEXEC) { errno=EINVAL; goto failed; }
		if (read_exact_at(source,data,bytes)) goto failed;
		do { n=pread(source,&extra,1,(off_t)bytes); } while (n<0 && errno==EINTR);
		if (n!=0) { if (n>0) errno=EIO; goto failed; }
		if (fstat(source,&st)) goto failed;
		if (st.st_size!=(off_t)bytes) { errno=EIO; goto failed; }
		flags=close(source); source=-1;
		if (flags) goto failed;
		if (copy_to_fd(target,data,bytes) || fchmod(target,0700)) goto failed;
		if (fcntl(target,F_ADD_SEALS,READER_SEALS)<0) goto failed;
		flags=fcntl(target,F_GET_SEALS);
		if (flags<0) goto failed;
		if (flags!=READER_SEALS) { errno=EINVAL; goto failed; }
		if (fstat(target,&st)) goto failed;
		if (!S_ISREG(st.st_mode) || st.st_size!=(off_t)bytes || (st.st_mode&07777)!=0700) { errno=EINVAL; goto failed; }
		if (read_exact_at(target,data,bytes)) goto failed;
		sha256_hex(data,bytes,actual);
		if (strcmp(actual,expected_sha256)) { errno=EBADMSG; goto failed; }
		if (!static_elf(data,bytes)) { errno=ENOEXEC; goto failed; }
		memcpy(row->path,path,strlen(path)+1); memcpy(row->sha256,actual,sizeof(actual));
		row->bytes=bytes; row->fd=target; free(data); return 0;
failed:
		saved=errno;
		if (probe>=0) (void)close(probe);
		if (source>=0) (void)close(source);
		if (target>=0) (void)close(target);
		free(data); errno=saved; return -1;
	}
#else
	(void)path; (void)expected_sha256; errno=ENOSYS; return -1;
#endif
}
