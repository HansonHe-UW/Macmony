import Foundation
import Virtualization
// A scripted session on a disposable copy of the post-setup seed (guest/runtime/work.h), without a window or a
// network. Prints where the serial log is. HR_PROF=1 adds the timing lines; HR_DRAW_MODE picks the draw policy.
// HR_WORK_DISK=<folder> keeps the copy there and shuts it down cleanly, so that a second run starts from what the
// first one left on its disk (the compiled-shader cache).
@main struct WorkloadTest {
    @MainActor static func main() async {
        signal(SIGPIPE,SIG_IGN)
        setbuf(stdout,nil)
        let fm=FileManager.default
        let base=URL.applicationSupportDirectory.appendingPathComponent("HarmonyRunner/Instances")
        let kept=ProcessInfo.processInfo.environment["HR_WORK_DISK"]
        let scratch=URL(fileURLWithPath:kept ?? "/private/tmp/hr-work-"+UUID().uuidString)
        do {
            let env=ProcessInfo.processInfo.environment
            guard env["HR_SIZE"] == nil || env["HR_SIZE"]=="1512x950",
                  env["HR_DPI"] == nil || env["HR_DPI"]=="160",
                  env["HR_SCALE"] != "2" else {throw TestError("Workload requires 1512x950 at 160 dpi")}
            guard ["0","1"].contains(env["HR_VK_USAGE"] ?? "0") else {
                throw TestError("Use HR_VK_USAGE=1 for counts. Shader export is disabled.")
            }
            let lock=try LabLock(base)
            defer {withExtendedLifetime(lock){}}
            if !fm.fileExists(atPath:scratch.path) {
                try fm.createDirectory(at:scratch,withIntermediateDirectories:false,attributes:[.posixPermissions:0o700])
            }
            let disk=scratch.appendingPathComponent("probe.img")
            let marker=scratch.appendingPathComponent(".macmony-workload")
            let folder=scratch.resolvingSymlinksInPath().standardizedFileURL.path
            let instances=base.resolvingSymlinksInPath().standardizedFileURL.path
            var dir=stat()
            guard folder != instances, !folder.hasPrefix(instances+"/"),
                  lstat(scratch.path,&dir)==0, (dir.st_mode&S_IFMT)==S_IFDIR,
                  dir.st_uid==getuid(), dir.st_mode&0o077==0 else {
                throw TestError("Use a private test directory outside Instances")
            }
            let existing=fm.fileExists(atPath:disk.path)
            if !existing {
                // HR_WORK_FROM=<folder>: start from that folder's disk instead of the seed, for runs that must all begin alike.
                let from=ProcessInfo.processInfo.environment["HR_WORK_FROM"].map {URL(fileURLWithPath:$0).appendingPathComponent("probe.img")}
                guard clonefile((from ?? base.appendingPathComponent("preview-seed-login/probe.img")).path,disk.path,0)==0
                    else {throw TestError("seed clone failed")}
            }
            defer {if kept==nil && !existing {try? fm.removeItem(at:disk)}}
            var file=stat()
            guard lstat(disk.path,&file)==0,(file.st_mode&S_IFMT)==S_IFREG,
                  file.st_uid==getuid(),file.st_nlink==1 else {throw TestError("Unsafe workload disk")}
            let identity=Data("\(file.st_dev):\(file.st_ino)".utf8)
            if existing {
                guard kept != nil, (try? Data(contentsOf:marker))==identity else {
                    throw TestError("Refusing an unrelated disk. Use HR_WORK_FROM to clone it.")
                }
            } else if kept != nil {
                try identity.write(to:marker,options:.withoutOverwriting)
            }
            guard chmod(disk.path,0o600)==0 else {throw TestError("clone permissions")}
            let lab=Lab(build:URL(fileURLWithPath:fm.currentDirectoryPath).appendingPathComponent("build"),data:scratch)
            let log=scratch.appendingPathComponent(kept==nil ? "work.log":"work-\(Int(Date().timeIntervalSince1970)).log")
            print("Workload",log.path)
            let vm=try Machine(lab:lab,log:log,rootName:"runtime.img",desktop:true,networkEnabled:false,
                               size:ScreenSize(width:1512,height:950),retina:false,
                               graphicsMode:.metalFX,checkGPU:true,scriptedWorkload:true)
            do {
                try await vm.boot()
                guard try await vm.request("HELLO").hasPrefix("HR1 aarch64 4096 ipc-ok msh=42 ") else {throw TestError("handshake")}
                let watcher=Task { @MainActor in
                    for _ in 0..<720 {
                        try await Task.sleep(for:.milliseconds(250))
                        let text=(try? String(contentsOf:log,encoding:.utf8)) ?? ""
                        if text.contains("WORK end ") {
                            try await Task.sleep(for:.seconds(3))
                            _=vm.endSession(save:kept != nil)
                            return
                        }
                    }
                    await vm.abort()
                }
                defer {watcher.cancel()}
                let result=try await vm.request("SESSION",timeout:200000)
                try await vm.shutdown()
                let text=try String(contentsOf:log,encoding:.utf8)
                let steps=text.split(whereSeparator:{$0.isNewline}).filter{$0.hasPrefix("WORK ")}
                    .compactMap{$0.split(separator:" ").dropFirst().first.map(String.init)}
                guard steps==["unlock","open","drag1","scroll1","pages1","drag2","scroll2","pages2","end"],
                      result=="RESULT 0",text.contains("SESSION boot complete"),text.contains("network_devices=0 eth0=0"),
                      (kept==nil || text.contains("SHUTDOWN unmounted=1")),text.contains("Power down"),
                      !text.contains("METAL fallback"),!text.contains("fault:"),!text.contains("renderer stopped")
                    else {throw TestError("invalid run")}
                if env["HR_PROF"]=="1" || env["HR_VK_USAGE"]=="1" {
                    guard text.contains("PACE "),text.contains("PROF ") else {throw TestError("Missing timing records")}
                }
                if env["HR_VK_USAGE"]=="1" {
                    guard ["VKU ","VKD ","VKP ","VKS "].allSatisfy({text.contains($0)}) else {
                        throw TestError("Incomplete Vulkan statistics")
                    }
                }
                print("PASS",result)
            } catch {await vm.abort();throw error}
        } catch {print("FAIL",error.localizedDescription);exit(1)}
    }
}
