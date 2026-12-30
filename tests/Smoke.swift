import Foundation
import Virtualization

@main struct Smoke {
    @MainActor static func main() async {
        signal(SIGPIPE,SIG_IGN)
        setbuf(stdout,nil)
        let build = URL(fileURLWithPath:FileManager.default.currentDirectoryPath).appendingPathComponent("build")
        let folder = build.appendingPathComponent("smoke")
        let lab = Lab(build:build, data:folder)
        do {
            try lab.prepare()
            let lock = try LabLock(folder)
            defer { withExtendedLifetime(lock) {} }
            var expected: String?
            if CommandLine.arguments.contains("--interrupt") {
                let instance=try Machine(lab:lab,log:folder.appendingPathComponent("interrupt.log"))
                try await instance.boot()
                guard try await instance.request("PING")=="PONG" else {throw TestError("missing heartbeat")}
                await instance.abort()
                guard instance.vm.state == .stopped else {throw TestError("VM failed to stop")}
                print("INTERRUPT: discarded lab VM after heartbeat")
            }
            for i in 0...3 {
                let log = folder.appendingPathComponent("boot-\(i).log")
                let instance = try Machine(lab: lab, log: log)
                do {
                    let start = Date()
                    try await instance.boot()
                    let hello = try await instance.request("HELLO")
                    print("Boot \(i) \(hello) in \(Int(Date().timeIntervalSince(start)*1000)) ms")
                    guard hello.hasPrefix("HR1 aarch64 4096 ipc-ok msh=42 ") else { throw TestError("ABI 或 msh 验收失败") }
                    guard try await instance.request("PING") == "PONG" else { throw TestError("心跳失败") }
                    let read = try await instance.request("READ")
                    print("read \(read)")
                    if let expected, read != "VALUE \(expected)" { throw TestError("持久化读回不匹配") }
                    if i<3 {
                        let marker = UUID().uuidString.lowercased().replacingOccurrences(of:"-",with:"")
                        guard try await instance.request("SAVE "+marker) == "SAVED" else { throw TestError("写盘失败") }
                        expected = marker
                        print("committed \(marker)")
                    }
                    if i==3 && CommandLine.arguments.contains("--graphics") {
                        let reply=try await instance.request("DISPLAY",timeout:55000)
                        print(reply)
                        guard reply=="DISPLAY OK 600" else {throw TestError("M1 display failed")}
                    }
                    try await instance.shutdown()
                    print("Powered off \(i)")
                } catch {
                    await instance.abort()
                    print("Serial: \(log.path)")
                    throw error
                }
            }
            print("PASS M0: 4 boots, 3 write / cold-read cycles")
        } catch {
            print("FAIL: \(error.localizedDescription) \(error)")
            exit(1)
        }
    }
}
