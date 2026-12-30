import Foundation
import Virtualization
@main struct PaceTest {
    @MainActor static func main() async {
        signal(SIGPIPE,SIG_IGN)
        setbuf(stdout,nil)
        let fm=FileManager.default
        let hud=ProcessInfo.processInfo.environment["HR_HUD_TEST"]=="1"
        let base=URL.applicationSupportDirectory.appendingPathComponent("HarmonyRunner/Instances")
        let scratch=URL(fileURLWithPath:"/private/tmp/hr-pace-"+UUID().uuidString)
        do {
            let lock=try LabLock(base)
            defer {withExtendedLifetime(lock){}}
            try fm.createDirectory(at:scratch,withIntermediateDirectories:false,attributes:[.posixPermissions:0o700])
            let disk=scratch.appendingPathComponent("probe.img")
            guard clonefile(base.appendingPathComponent("preview-seed-login/probe.img").path,disk.path,0)==0
                else {throw TestError("seed clone failed")}
            defer {try? fm.removeItem(at:disk)}
            guard chmod(disk.path,0o600)==0 else {throw TestError("clone permissions")}
            print("Pacing",scratch.path)
            let lab=Lab(build:URL(fileURLWithPath:fm.currentDirectoryPath).appendingPathComponent("build"),data:scratch)
            let log=scratch.appendingPathComponent("pace.log")
            let vm=try Machine(lab:lab,log:log,rootName:"runtime.img",desktop:true,networkEnabled:false,
                               reduceEffects:true,graphicsMode:.metalFX,checkGPU:true,paceTest:true)
            do {
                try await vm.boot()
                guard try await vm.request("HELLO").hasPrefix("HR1 aarch64 4096 ipc-ok msh=42 ") else {throw TestError("handshake")}
                let watcher=Task { @MainActor in
                    for _ in 0..<300 {
                        try await Task.sleep(for:.milliseconds(250))
                        let text=(try? String(contentsOf:log,encoding:.utf8)) ?? ""
                        if text.contains(hud ? "HUD end=":"MOTION end=") || text.contains("BOOT 55s ") {
                            _=vm.endSession()
                            return
                        }
                    }
                    await vm.abort()
                }
                defer {watcher.cancel()}
                let result=try await vm.request("SESSION",timeout:90000)
                try await vm.shutdown()
                let text=try String(contentsOf:log,encoding:.utf8)
                guard result=="RESULT 0",text.contains("MOTION end="),text.contains("samples=1440"),
                      !hud || (text.contains("HUD end=") && text.contains("samples=120")),
                      text.contains("network_devices=0 eth0=0"),
                      text.contains("SESSION boot complete"),text.contains("different=0"),!text.contains("METAL fallback"),
                      !text.contains("fault:"),!text.contains("renderer stopped") else {throw TestError("invalid timing run")}
                print("PASS",result)
            } catch {await vm.abort();throw error}
        } catch {print("FAIL",error.localizedDescription);exit(1)}
    }
}
