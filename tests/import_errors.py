import os,subprocess,sys,zipfile,tempfile,unittest,struct,io
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"installer"))
from instance import publish,require_room,host
class InvalidPackages(unittest.TestCase):
    def fail_import(self,reason,op,expected):
        with tempfile.TemporaryDirectory(dir="build") as tmp:
            folder=Path(tmp).resolve()
            src=folder/"input";src.mkdir()
            target=src/"update.zip"
            if reason=="space":
                # Synthetic sparse ZIP64 advertises a full-sized payload.
                # No firmware content is needed to exercise the disk guard.
                from download import SIZE
                buf=io.BytesIO()
                with zipfile.ZipFile(buf,"w",zipfile.ZIP_DEFLATED) as z:
                    z.writestr("package_info",b"deviceModel=HAD-W24\nversionCode=20700105\n")
                    item=zipfile.ZipInfo("update.bin")
                    item.compress_type=zipfile.ZIP_DEFLATED
                    item.extra=struct.pack("<HHQ",1,8,16666632208)
                    z.writestr(item,b"example")
                raw=bytearray(buf.getvalue())
                entry=raw.rindex(b"PK\x01\x02")
                struct.pack_into("<I",raw,entry+24,0xffffffff)
                with open(target,"wb") as out:
                    out.write(raw[:-22]);out.seek(SIZE-22);out.write(raw[-22:])
            elif reason=="truncated": target.write_bytes(b"PK incomplete")
            else:
                model="Other" if reason=="model" else "HAD-W24"
                code="20700104" if reason=="version" else "20700105"
                with zipfile.ZipFile(target,"w",zipfile.ZIP_DEFLATED) as z:
                    z.writestr('package_info',f"deviceModel={model}\nversionCode={code}\n")
                    z.writestr("update.bin",bytes(4100))
            before=target.stat()
            data=folder/"temp"
            if op=="INSTALL":
                data.mkdir();subprocess.run(["cp","-c","build/seed.img",data/"probe.img"],check=True)
            with self.assertRaises(subprocess.CalledProcessError):host(op,data,src)
            log=next(data.glob('*.log')).read_text()
            self.assertIn(expected,log)
            self.assertIn("adapters=0 dhcp=0",log)
            self.assertIn("LINUX network_devices=0 eth0=0",log)
            self.assertNotIn("NETWORK run/net",log)
            self.assertEqual(before.st_mtime_ns,target.stat().st_mtime_ns)
            self.assertEqual(before.st_size,target.stat().st_size)
    def test_model(self):self.fail_import("model","CHECK","unsupported model")
    def test_version(self):self.fail_import("version","CHECK","unsupported firmware")
    def test_truncated(self):self.fail_import("truncated","CHECK","not an update package")
    def test_space(self):self.fail_import("space","INSTALL","insufficient space")
    def test_no_publish(self):
        with tempfile.TemporaryDirectory(dir="build") as tmp:
            root=Path(tmp)
            stage=root/'staging';stage.mkdir()
            with self.assertRaises(ValueError):publish(stage,root/'active')
            original=root/'active';original.mkdir()
            (original/'value').write_text('unchanged')
            (stage/'verified.json').write_text('{}')
            with self.assertRaises(FileExistsError):publish(stage,original)
            self.assertEqual((original/'value').read_text(),'unchanged')
            with self.assertRaises(OSError):require_room(100,200)
unittest.main(verbosity=2)
