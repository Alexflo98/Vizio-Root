#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Actual preparation/collector/assembler flow over a local framed fixture peer.

The only content trust substitutions are the existing synthetic factory module
and mute-module SHA fixtures. No SSH, TV, real keeper or proprietary bytes.
"""
import base64
import copy
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

import prepare_held as P
import held_reader as H
import test_capture_mute as S

F = S.F
PEER = r'''
import base64,json,os,struct,sys
run,mode,path=sys.argv[1:4]
records=json.load(open(path));index=0;beats=0
def read(n):
    data=b''
    while len(data)<n:
        part=os.read(0,n-len(data))
        if not part:sys.exit(0)
        data+=part
    return data
def write(data):
    while data:
        n=os.write(1,data);data=data[n:]
hello='MG186-HELD-READ-REHEARSAL-1 '+run
if len(sys.argv)==5:hello='MG186-HELD-READ-SEALED-REHEARSAL-2 '+run+' '+sys.argv[4]
write((hello+'\n').encode())
while True:
    length,cap,timeout=struct.unpack('!III',read(12));body=read(length)
    if not length:
        beats+=1
        status=5 if mode=='final-heartbeat-failure' and beats==3 else 0
        write(struct.pack('!III',status,0,0))
        if status:sys.exit(1)
        continue
    if index>=len(records):sys.exit(6)
    record=records[index];index+=1
    if body!=base64.b64decode(record['body']):sys.exit(7)
    if mode=='capture-failure' and index==10:
        write(struct.pack('!III',2,0,0));sys.exit(1)
    output=base64.b64decode(record['output'])
    if len(output)>cap:sys.exit(8)
    write(struct.pack('!III',0,len(output),0)+output)
'''


class PreparationTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name); self.number = 0
        self.options = dict(factory=S.T.factory(), expected_boot_id=F.BOOT, expected_run=F.RUN,
            expected_tag=F.TAG, expected_usb_trial=F.USB_TRIAL,
            cached_reader=copy.deepcopy(S.L.READERS["cached"]), uncached_reader=copy.deepcopy(S.L.READERS["uncached"]),
            metadata_reader=copy.deepcopy(S.T.READERS["metadata"]), register_reader=copy.deepcopy(S.T.READERS["registers"]),
            usb_mount=S.T.MOUNT, usb_device=S.T.DEVICE, supplemental_spans=[],
            wall=lambda:F.NOW, monotonic=lambda:100)
        records=[]
        class Recording(S.CombinedReader):
            def run(self,argv,*,max_bytes,timeout):
                data=super().run(argv,max_bytes=max_bytes,timeout=timeout)
                records.append({"body":base64.b64encode(b"".join(x.encode()+b"\0" for x in argv)).decode(),
                                "output":base64.b64encode(data).decode()})
                return data
        source=Recording();S.S.collect(source,self.root/"baseline",**self.options)
        self.f=source.context.fixture
        self.frames=self.root/"frames.json";self.frames.write_text(json.dumps(records))
        self.build_directory=self.root/"build";self.build_directory.mkdir()
        self.write_build()

    def write_build(self):
        for name in P.A.BUILD_KEYS:
            (self.build_directory/self.f.build["artifacts"][name]["path"]).write_bytes(self.f.blobs[name])
        self.build_path=self.build_directory/"build.json"
        raw=P.R.json_bytes(self.f.build);self.build_path.write_bytes(raw);self.build_pin=P.R.sha(raw)

    def peer(self,mode="normal",sealed=False):
        argv=[sys.executable,"-c",PEER,F.RUN,mode,str(self.frames)];extra={}
        if sealed:
            bindings={role:self.options[option] for role,option in zip(H.ROLES,H.ROLE_OPTIONS)}
            argv.append(H.binding_spec(bindings)[1]);extra['reader_bindings']=bindings
        reader=H.HeldReader(argv,F.RUN,rehearsal=True,**extra)
        self.addCleanup(reader.close)
        return reader

    def invoke(self,reader,**changes):
        self.number+=1;self.output=self.root/("prepared-"+str(self.number))
        args=dict(build_path=self.build_path,build_sha256=self.build_pin,
                  capture_options=self.options,rehearsal=True,wall=lambda:F.NOW)
        args.update(changes)
        with mock.patch.object(P.A,"EXPECTED_MODULE_SHA256",F.sha(self.f.blobs["module"])):
            return P.prepare(reader,self.output,**args)

    def reject(self,reader=None,exception=ValueError,**changes):
        reader=reader or self.peer()
        with self.assertRaises(exception):self.invoke(reader,**changes)
        self.assertTrue(reader.failed);self.assertTrue(reader.closed)
        self.assertIsNotNone(reader.proc.poll())
        self.assertFalse((self.output/"prepared.json").exists())
        if self.output.exists():
            failure=json.loads((self.output/"failure.json").read_text())
            self.assertEqual(failure["status"],"FAILED")
            self.assertFalse(failure["launch_ready"])
        return reader

    def test_success_keeps_same_reader_open_and_binds_exact_saved_bytes(self):
        reader=self.peer();process=reader.proc
        prepared=self.invoke(reader)
        self.assertIs(reader.proc,process);self.assertIsNone(process.poll())
        self.assertFalse(reader.closed);self.assertFalse(reader.failed)
        reader.heartbeat();self.assertEqual(reader.calls,54)
        self.assertEqual((self.output/"prepared.json").read_bytes(),P.R.json_bytes(prepared))
        self.assertEqual(prepared["expires_at"],F.NOW+60)
        self.assertEqual(prepared["final_heartbeat_at"],F.NOW)
        self.assertEqual(prepared["local_transport_pid"],process.pid)
        capture=P.A.read_manifest(self.output/"capture/capture.json",prepared["capture_binding_sha256"])
        blobs=P.A.read_artifacts(self.f.build,self.build_directory,P.A.BUILD_KEYS)
        blobs.update(P.A.read_artifacts(capture,self.output/"capture",P.A.CAPTURE_KEYS))
        with mock.patch.object(P.A,"EXPECTED_MODULE_SHA256",F.sha(self.f.blobs["module"])):
            expected,report=P.A.assemble_bytes(self.f.build,capture,blobs,expected_run=F.RUN,
                expected_boot_id=F.BOOT,expected_tag=F.TAG,now=F.NOW,rehearsal=True)
        report.update(build_binding_sha256=self.build_pin,capture_binding_sha256=prepared["capture_binding_sha256"])
        self.assertEqual((self.output/"package/zImage-mute").read_bytes(),expected)
        self.assertEqual((self.output/"package/package.json").read_bytes(),P.R.json_bytes(report))
        for key in ("package","package_report"):
            item=prepared[key];raw=P.A.read_regular(self.output/item["path"])
            self.assertEqual((len(raw),P.R.sha(raw)),(item["bytes"],item["sha256"]))
        for flag in ("launch_ready","protected_inventory_complete","exclusive_driver_state_verified",
                     "physical_retention_verified","keeper_lifetime_hardware_verified","reader_files_pinned"):
            self.assertIs(prepared[flag],False)
        self.assertEqual(prepared["kind"],"rehearsal")
        self.assertTrue(prepared["valid_only_while_same_reader_remains_open"])

    def test_sealed_binding_survives_actual_capture_and_package_record(self):
        reader=self.peer(sealed=True);prepared=self.invoke(reader)
        self.assertTrue(prepared['sealed_reader_copies_acknowledged'])
        self.assertEqual(prepared['sealed_reader_bundle_sha256'],reader.reader_binding_sha256)
        self.assertEqual(prepared['sealed_reader_copies'],reader.reader_bindings)
        session=json.loads((self.output/'capture/session.json').read_text())
        self.assertEqual(session['reader_digest_scope'],'sealed-executable-copy')
        self.assertEqual(session['sealed_reader_bundle_sha256'],reader.reader_binding_sha256)
        self.assertFalse(prepared['reader_files_pinned']);self.assertFalse(prepared['launch_ready'])
        self.assertEqual(reader.calls,54);reader.heartbeat()

    def test_changed_sealed_bundle_cannot_approve_preparation(self):
        reader=self.peer(sealed=True);capture=reader.capture
        def changed(*args,**kwargs):
            result=capture(*args,**kwargs);reader._reader_binding_sha256='0'*64;return result
        with mock.patch.object(reader,'capture',side_effect=changed):self.reject(reader)

    def test_wrong_run_kind_and_rehearsal_fail_before_file_reads(self):
        for variant in ("run","kind","mode","not-bool"):
            reader=self.peer();changes={}
            if variant=="run":changes["capture_options"]=dict(self.options,expected_run="a"*32)
            if variant=="kind":reader._kind="captured"
            if variant=="mode":changes["rehearsal"]=False
            if variant=="not-bool":changes["rehearsal"]=1
            with mock.patch.object(P.A,"read_manifest",wraps=P.A.read_manifest) as read:
                self.reject(reader,**changes);read.assert_not_called()
            self.assertEqual(reader.calls,0);self.assertFalse(self.output.exists())

    def test_prior_command_or_extended_deadline_is_refused(self):
        reader=self.peer()
        first=json.loads(self.frames.read_text())[0]
        argv=base64.b64decode(first["body"]).rstrip(b"\0").decode().split("\0")
        reader.run(argv,max_bytes=4096,timeout=2)
        self.reject(reader);self.assertEqual(reader.calls,1)
        reader=self.peer();reader.deadline+=60
        self.reject(reader);self.assertEqual(reader.calls,0)

    def test_wrong_build_pin_or_missing_manifest_does_not_capture(self):
        reader=self.reject(build_sha256="0"*64)
        self.assertEqual(reader.calls,0)
        reader=self.reject(build_path=self.root/"missing",exception=OSError)
        self.assertEqual(reader.calls,0)

    def test_build_artifact_bytes_and_symlinks_are_checked_before_capture(self):
        path=self.build_directory/self.f.build["artifacts"]["image"]["path"]
        raw=path.read_bytes();path.write_bytes(b"x"+raw[1:])
        self.assertEqual(self.reject().calls,0)
        path.unlink();replacement=self.build_directory/"replacement";replacement.write_bytes(raw)
        path.symlink_to(replacement.name)
        self.assertEqual(self.reject().calls,0)

    def test_build_identity_mismatch_does_not_capture(self):
        self.f.build["run"]="a"*32;self.write_build()
        self.assertEqual(self.reject().calls,0)

    def test_capture_transport_failure_keeps_partial_evidence(self):
        reader=self.reject(self.peer("capture-failure"))
        self.assertEqual(reader.calls,10)
        self.assertTrue((self.output/"capture/failure.json").exists())
        self.assertFalse((self.output/"package").exists())

    def test_changed_serialized_capture_session_and_artifact_are_refused(self):
        for name in ("capture.json","session.json","logger-after/ram-cached.bin"):
            with self.subTest(name=name):
                reader=self.peer();original=reader.capture
                def corrupt(output,**options):
                    result=original(output,**options)
                    if name.endswith(".bin"):
                        path=output/result[0]["artifacts"]["ram_cached"]["path"]
                        data=path.read_bytes();path.write_bytes(b"x"+data[1:])
                    else:
                        path=output/name;path.write_bytes(path.read_bytes()+b" ")
                    return result
                with mock.patch.object(reader,"capture",side_effect=corrupt):self.reject(reader)
                self.assertEqual(reader.calls,54)
                self.assertFalse((self.output/"package").exists())

    def test_changed_capture_return_value_is_not_trusted(self):
        reader=self.peer();original=reader.capture
        def corrupt(output,**options):
            capture,session=original(output,**options);capture["run"]="a"*32
            return capture,session
        with mock.patch.object(reader,"capture",side_effect=corrupt):self.reject(reader)

    def test_transport_identity_and_deadline_changes_are_refused(self):
        for field,value in (("run_id","a"*32),("_kind","captured"),("started",1),("deadline",10**12)):
            with self.subTest(field=field):
                reader=self.peer();original=reader.capture
                def change(output,**options):
                    result=original(output,**options);setattr(reader,field,value);return result
                with mock.patch.object(reader,"capture",side_effect=change):self.reject(reader)
        reader=self.peer();other=self.peer();original=reader.capture;process=reader.proc
        def replace(output,**options):
            result=original(output,**options);reader.proc=other.proc;return result
        with mock.patch.object(reader,"capture",side_effect=replace):self.reject(reader)
        self.assertIs(reader.proc,process);self.assertIsNotNone(process.poll())
        self.assertIsNone(other.proc.poll())

    def test_invalid_actual_assembly_never_publishes_a_package(self):
        self.f.put("config",self.f.blobs["config"].replace(b"# CONFIG_MMC is not set",b"CONFIG_MMC=y"))
        self.write_build();reader=self.reject()
        self.assertEqual(reader.calls,54)
        self.assertFalse((self.output/"package").exists())

    def test_saved_package_and_report_corruption_is_refused(self):
        original=P.A.publish
        for name in ("zImage-mute","package.json"):
            with self.subTest(name=name):
                def corrupt(output,package,report):
                    original(output,package,report)
                    path=output/name;raw=path.read_bytes();path.write_bytes(b"x"+raw[1:])
                with mock.patch.object(P.A,"publish",side_effect=corrupt):self.reject()
                self.assertTrue((self.output/"package"/name).exists())

    def test_publication_failure_after_package_write_retains_evidence(self):
        original=P.A.publish
        def fail(output,package,report):
            original(output,package,report);raise OSError("Synthetic publication failure")
        with mock.patch.object(P.A,"publish",side_effect=fail):self.reject(exception=OSError)
        self.assertTrue((self.output/"package/zImage-mute").exists())
        self.assertTrue((self.output/"package/package.json").exists())

    def test_final_heartbeat_failure_keeps_package_without_prepared_record(self):
        reader=self.reject(self.peer("final-heartbeat-failure"))
        self.assertEqual(reader.calls,54)
        self.assertTrue((self.output/"package/package.json").exists())
        failure=json.loads((self.output/"failure.json").read_text())
        self.assertEqual(failure["phase"],"final heartbeat")

    def test_capture_expiry_and_backward_wall_clock_apply_even_in_rehearsal(self):
        original=P.A.publish
        for late in (F.NOW+61,F.NOW-1):
            now=[F.NOW]
            def change(output,package,report):
                original(output,package,report);now[0]=late
            with mock.patch.object(P.A,"publish",side_effect=change):
                self.reject(wall=lambda:now[0])
            self.assertTrue((self.output/"package/package.json").exists())

    def test_final_commit_failure_and_expiry_preserve_pending_not_success(self):
        original_link=P.os.link
        def fail(source,destination):
            if destination.name=="prepared.json":raise OSError("Synthetic final link failure")
            return original_link(source,destination)
        with mock.patch.object(P.os,"link",side_effect=fail):self.reject(exception=OSError)
        self.assertTrue((self.output/".prepared.pending").exists())
        now=[F.NOW];original_write=P.R.write_new
        def expire(path,data):
            original_write(path,data)
            if path.name==".prepared.pending":now[0]=F.NOW+61
        with mock.patch.object(P.R,"write_new",side_effect=expire):self.reject(wall=lambda:now[0])
        self.assertTrue((self.output/".prepared.pending").exists())

    def test_existing_output_is_preserved_and_reader_poisoned(self):
        reader=self.peer();target=self.root/"existing";target.mkdir();sentinel=target/"keep";sentinel.write_bytes(b"saved")
        with self.assertRaises(FileExistsError):
            P.prepare(reader,target,build_path=self.build_path,build_sha256=self.build_pin,
                capture_options=self.options,rehearsal=True,wall=lambda:F.NOW)
        self.assertTrue(reader.failed);self.assertTrue(reader.closed)
        self.assertEqual(list(target.iterdir()),[sentinel]);self.assertEqual(sentinel.read_bytes(),b"saved")


if __name__=="__main__":unittest.main()
