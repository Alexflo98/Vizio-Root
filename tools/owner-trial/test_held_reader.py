#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the actual host transport with local framed subprocesses, no SSH."""
import base64
import copy
import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile
import time
import unittest
from unittest import mock

import held_reader as H
import test_capture_mute as S

RUN = "a"*32
BINDINGS = {role: {"path": "/tmp/reader-"+role, "digest": str(i+1)*64}
            for i, role in enumerate(H.ROLES)}
PEER = r'''
import base64,json,os,struct,sys,time
mode,run=sys.argv[1:3]
def emit(data):
    if mode=='fragment':
        for i in range(0,len(data),7):
            os.write(1,data[i:i+7])
    else: os.write(1,data)
def read(n):
    data=b''
    while len(data)<n:
        part=os.read(0,n-len(data))
        if not part: sys.exit(0)
        data+=part
    return data
prefix='MG186-HELD-READ-REHEARSAL-1'
if mode=='wrong-kind':prefix='MG186-HELD-READ-1'
if mode=='wrong-run':run='b'*32
if mode=='startup-eof':sys.exit(0)
if mode=='sealed':
    prefix='MG186-HELD-READ-SEALED-REHEARSAL-2';run+=' '+sys.argv[3]
emit((prefix+' '+run+'\n').encode())
records=json.load(open(sys.argv[3])) if mode=='collector' else []
i=0
while True:
    size,limit,timeout=struct.unpack('!III',read(12));body=read(size)
    if not size:
        emit(struct.pack('!III',0,0,0));continue
    if mode=='sleep':time.sleep(5)
    if mode=='eof':sys.exit(0)
    if mode=='unframed-error':os.write(2,b'bad peer\n');time.sleep(5)
    output=b'payload\0\xff';error=b'';status=0
    if mode=='collector':
        expected=records[i];i+=1
        if body!=base64.b64decode(expected['body']):sys.exit(8)
        output=base64.b64decode(expected['output'])
    if mode=='child-error':status=2;error=b'child failure'
    if mode=='status-only':status=5
    if mode=='oversize':emit(struct.pack('!III',0,limit+1,0));time.sleep(5)
    if mode=='stderr-oversize':emit(struct.pack('!III',0,0,4097));time.sleep(5)
    if mode=='short':emit(struct.pack('!III',0,20,0)+b'ab');sys.exit(0)
    if mode=='bad-heartbeat':output=b''
    emit(struct.pack('!III',status,len(output),len(error))+output+error)
'''


class HeldReaderTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def peer(self, mode="normal", **kw):
        reader = H.HeldReader([sys.executable,"-c",PEER,mode,RUN,*kw.pop("extra",[])],
                              RUN,rehearsal=True,**kw)
        self.addCleanup(reader.close)
        return reader

    def test_fragmented_binary_response_and_heartbeat(self):
        reader=self.peer("fragment")
        self.assertEqual(reader.run(["cat","/file"],max_bytes=100,timeout=1),b"payload\0\xff")
        reader.heartbeat()
        self.assertEqual(reader.calls,1)
        self.assertEqual(reader.kind,"rehearsal")

    def test_wrong_handshake_run_kind_and_early_eof(self):
        for mode in ("wrong-kind","wrong-run","startup-eof"):
            with self.subTest(mode=mode),self.assertRaises(ValueError):self.peer(mode)

    def test_response_failures_poison_and_reap_without_retry(self):
        for mode in ("eof","unframed-error","child-error","status-only","oversize","stderr-oversize","short"):
            with self.subTest(mode=mode):
                reader=self.peer(mode)
                with self.assertRaises((ValueError,TimeoutError)):
                    reader.run(["cat","/file"],max_bytes=100,timeout=1)
                self.assertTrue(reader.failed);self.assertTrue(reader.closed)
                self.assertIsNotNone(reader.proc.poll())
                with self.assertRaises(ValueError):reader.run(["cat"],max_bytes=1,timeout=1)

    def test_timeout_is_bounded_and_poisoned(self):
        reader=self.peer("sleep");started=time.monotonic()
        with self.assertRaises((TimeoutError,ValueError)):
            reader.run(["cat"],max_bytes=100,timeout=.05)
        self.assertLess(time.monotonic()-started,1.5)
        self.assertTrue(reader.failed)

    def test_local_argv_and_limit_validation(self):
        cases=[([],10,1),(["cat",""],10,1),(["cat","x\0y"],10,1),(["cat","é"],10,1),
               (["x"]*21,10,1),(["x"*8192],10,1),(["cat"],-1,1),(["cat"],131073,1),
               (["cat"],True,1),(["cat"],1,0),(["cat"],1,11),(["cat"],1,float("nan"))]
        for argv,limit,timeout in cases:
            with self.subTest(argv=repr(argv)[:30],limit=limit,timeout=timeout):
                reader=self.peer()
                with self.assertRaises((ValueError,UnicodeError)):
                    reader.run(argv,max_bytes=limit,timeout=timeout)
                self.assertTrue(reader.closed)

    def test_54_commands_leave_session_open_for_heartbeat(self):
        reader=self.peer()
        for _ in range(54):reader.run(["cat"],max_bytes=100,timeout=1)
        reader.heartbeat();self.assertIsNone(reader.proc.poll())
        with self.assertRaises(ValueError):reader.run(["cat"],max_bytes=100,timeout=1)
        self.assertTrue(reader.failed)

    def test_global_deadline_and_backward_clock_are_not_renewed(self):
        for delta in (-1,60):
            now=[100.0];reader=self.peer(monotonic=lambda:now[0]);now[0]+=delta
            with self.assertRaises(ValueError):reader.heartbeat()
            self.assertTrue(reader.failed)

    def test_explicit_close_is_idempotent_and_reaps(self):
        reader=self.peer();reader.close();reader.close()
        self.assertIsNotNone(reader.proc.poll())
        with self.assertRaises(ValueError):reader.heartbeat()

    def test_capture_run_must_equal_held_run_before_read_commands(self):
        reader=self.peer()
        with self.assertRaises(ValueError):reader.capture(self.root/'wrong',expected_run='b'*32)
        self.assertTrue(reader.failed);self.assertEqual(reader.calls,0)
        self.assertFalse((self.root/'wrong').exists())

    def test_sealed_handshake_binds_ordered_roles_and_freezes_inputs(self):
        source=copy.deepcopy(BINDINGS)
        raw='profile=mg186-sealed-readers-v1\n'+''.join(
            role+'='+source[role]['path']+' '+source[role]['digest']+'\n'
            for role in ('cached','uncached','metadata','registers'))
        digest=hashlib.sha256(raw.encode()).hexdigest()
        reader=self.peer('sealed',extra=[digest],reader_bindings=source)
        source['cached']['digest']='f'*64
        view=reader.reader_bindings;view['cached']['path']='/tmp/changed'
        self.assertEqual(reader.reader_binding_sha256,digest)
        self.assertEqual(reader.reader_bindings['cached'],{'path':'/tmp/reader-cached','sha256':'1'*64})
        reader.heartbeat()

    def test_sealed_and_legacy_protocols_cannot_downgrade_or_mix_bundles(self):
        for mode,extra,bindings in [('normal',[],BINDINGS),('sealed',['0'*64],BINDINGS),
                                   ('sealed',[H.binding_spec(BINDINGS)[1]],None)]:
            with self.subTest(mode=mode,bindings=bindings is not None),self.assertRaises(ValueError):
                self.peer(mode,extra=extra,reader_bindings=bindings)

    def test_invalid_sealed_bindings_fail_before_process_start(self):
        variants=[{},dict(BINDINGS,extra={}),dict(BINDINGS,cached=None)]
        duplicate=copy.deepcopy(BINDINGS);duplicate['uncached']['path']=duplicate['cached']['path'];variants.append(duplicate)
        wrong=copy.deepcopy(BINDINGS);wrong['metadata']['digest']='G'*64;variants.append(wrong)
        with mock.patch.object(H.subprocess,'Popen') as spawn:
            for bindings in variants:
                with self.assertRaises(ValueError):
                    H.HeldReader(['never'],RUN,rehearsal=True,reader_bindings=bindings)
            spawn.assert_not_called()

    def test_capture_rejects_other_sealed_reader_pins_before_io(self):
        digest=H.binding_spec(BINDINGS)[1]
        reader=self.peer('sealed',extra=[digest],reader_bindings=BINDINGS)
        options={option:copy.deepcopy(BINDINGS[role]) for role,option in zip(H.ROLES,H.ROLE_OPTIONS)}
        options['metadata_reader']['digest']='f'*64
        with self.assertRaises(ValueError):reader.capture(self.root/'wrong-sealed',expected_run=RUN,**options)
        self.assertEqual(reader.calls,0);self.assertTrue(reader.failed)
        self.assertFalse((self.root/'wrong-sealed').exists())

    def test_ssh_launch_is_strict_pinned_and_does_not_disable_stdin(self):
        key=self.root/"identity";hosts=self.root/"known_hosts"
        key.write_text("fixture");hosts.write_text("fixture")
        with mock.patch.object(H.HeldReader,"__init__",return_value=None) as ctor:
            H.HeldReader.ssh("example.invalid",key,hosts,worker="/tmp/held-worker",
                             worker_sha256="c"*64,expected_run=RUN)
        argv=ctor.call_args.args[0]
        self.assertNotIn("-n",argv);self.assertIn("StrictHostKeyChecking=yes",argv)
        self.assertIn("GlobalKnownHostsFile=/dev/null",argv)
        self.assertIn("sha256sum /tmp/held-worker",argv[-1])
        self.assertTrue(argv[-1].endswith("exec /tmp/held-worker "+RUN))
        self.assertEqual(ctor.call_args.kwargs,{"rehearsal":False})

    def test_complete_collectors_use_one_live_local_framed_process(self):
        records=[]
        class Recording(S.CombinedReader):
            def run(self,argv,*,max_bytes,timeout):
                output=super().run(argv,max_bytes=max_bytes,timeout=timeout)
                records.append({'body':base64.b64encode(b''.join(x.encode()+b'\0' for x in argv)).decode(),
                                'output':base64.b64encode(output).decode()})
                return output
        args=dict(factory=S.T.factory(),expected_boot_id=S.F.BOOT,expected_run=S.F.RUN,
                  expected_tag=S.F.TAG,expected_usb_trial=S.F.USB_TRIAL,
                  cached_reader=S.L.READERS['cached'],uncached_reader=S.L.READERS['uncached'],
                  metadata_reader=S.T.READERS['metadata'],register_reader=S.T.READERS['registers'],
                  usb_mount=S.T.MOUNT,usb_device=S.T.DEVICE,supplemental_spans=[],
                  wall=lambda:S.F.NOW,monotonic=lambda:100)
        baseline,_=S.S.collect(Recording(),self.root/'baseline',**args)
        fixture=self.root/'frames.json';fixture.write_text(json.dumps(records))
        # The local peer run is RUN; this integration deliberately uses the
        # same run for capture. Both values are synthetic, never live approval.
        args['expected_run']=RUN
        reader=self.peer('collector',extra=[str(fixture)])
        captured,session=reader.capture(self.root/'framed',**args)
        self.assertEqual(reader.calls,54);reader.heartbeat()
        self.assertIsNone(reader.proc.poll())
        self.assertEqual(captured['artifacts'],baseline['artifacts'])
        self.assertFalse(session['launch_ready'])
        self.assertEqual(session['kind'],'rehearsal')

    def test_ssh_sealed_arguments_follow_canonical_role_order(self):
        key=self.root/'id';hosts=self.root/'known';key.write_text('fixture');hosts.write_text('fixture')
        bindings={role:copy.deepcopy(BINDINGS[role]) for role in reversed(H.ROLES)}
        with mock.patch.object(H.HeldReader,'__init__',return_value=None) as ctor:
            H.HeldReader.ssh('example.invalid',key,hosts,worker='/tmp/worker',worker_sha256='e'*64,
                             expected_run=RUN,reader_bindings=bindings)
        expected=['/tmp/worker',RUN]+[value for role in H.ROLES
            for value in (BINDINGS[role]['path'],BINDINGS[role]['digest'])]
        self.assertTrue(ctor.call_args.args[0][-1].endswith('exec '+' '.join(expected)))
        self.assertEqual(ctor.call_args.kwargs['reader_bindings'],BINDINGS)


if __name__=="__main__":unittest.main()
