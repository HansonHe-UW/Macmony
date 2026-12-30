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
        // HR_FRAME_TRIAL=1: the drawing trial (guest/runtime/trial.h) on a still desktop; with HR_TRIAL_BUSY=1 while
        // the scripted use of the desktop goes on.
        let env=ProcessInfo.processInfo.environment
        let trial=env["HR_FRAME_TRIAL"]=="1",used=(!trial || env["HR_TRIAL_BUSY"]=="1")
        if used {setenv("HR_WORK","1",1)}
        let last=used ? "WORK end ":"TRIAL end "
        let fm=FileManager.default
        let base=URL.applicationSupportDirectory.appendingPathComponent("HarmonyRunner/Instances")
        let kept=ProcessInfo.processInfo.environment["HR_WORK_DISK"]
        let scratch=URL(fileURLWithPath:kept ?? "/private/tmp/hr-work-"+UUID().uuidString)
        do {
            let lock=try LabLock(base)
            defer {withExtendedLifetime(lock){}}
            if !fm.fileExists(atPath:scratch.path) {
                try fm.createDirectory(at:scratch,withIntermediateDirectories:false,attributes:[.posixPermissions:0o700])
            }
            let disk=scratch.appendingPathComponent("probe.img")
            if !fm.fileExists(atPath:disk.path) {
                // HR_WORK_FROM=<folder>: start from that folder's disk instead of the seed, for runs that must all begin alike.
                let from=ProcessInfo.processInfo.environment["HR_WORK_FROM"].map {URL(fileURLWithPath:$0).appendingPathComponent("probe.img")}
                guard clonefile((from ?? base.appendingPathComponent("preview-seed-login/probe.img")).path,disk.path,0)==0
                    else {throw TestError("seed clone failed")}
            }
            defer {if kept==nil {try? fm.removeItem(at:disk)}}
            guard chmod(disk.path,0o600)==0 else {throw TestError("clone permissions")}
            let lab=Lab(build:URL(fileURLWithPath:fm.currentDirectoryPath).appendingPathComponent("build"),data:scratch)
            let log=scratch.appendingPathComponent(kept==nil ? "work.log":"work-\(Int(Date().timeIntervalSince1970)).log")
            print("Workload",log.path)
            let vm=try Machine(lab:lab,log:log,rootName:"runtime.img",desktop:true,networkEnabled:false,
                               graphicsMode:.metalFX,checkGPU:true)
            do {
                try await vm.boot()
                guard try await vm.request("HELLO").hasPrefix("HR1 aarch64 4096 ipc-ok msh=42 ") else {throw TestError("handshake")}
                let watcher=Task { @MainActor in
                    for _ in 0..<720 {
                        try await Task.sleep(for:.milliseconds(250))
                        let text=(try? String(contentsOf:log,encoding:.utf8)) ?? ""
                        if text.contains(last) && (!trial || text.contains("TRIAL end ") || text.contains("TRIAL no host")) {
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
                guard result=="RESULT 0",text.contains(last),text.contains("network_devices=0 eth0=0"),
                      !text.contains("METAL fallback"),!text.contains("fault:"),!text.contains("renderer stopped")
                    else {throw TestError("invalid run")}
                print("PASS",result)
            } catch {await vm.abort();throw error}
        } catch {print("FAIL",error.localizedDescription);exit(1)}
    }
}
