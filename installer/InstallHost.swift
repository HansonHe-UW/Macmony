import Foundation
import Virtualization

@main struct InstallHost {
    @MainActor static func main() async {
        signal(SIGPIPE,SIG_IGN)
        setbuf(stdout,nil)
        let args=CommandLine.arguments
        guard args.count==3 || args.count==4, ["SELFTEST","CHECK","INSTALL","VERIFY","PROBE","BOOT"].contains(args[1]) else {
            print("usage: install-host SELFTEST|CHECK|INSTALL|VERIFY|PROBE|BOOT instance-directory [read-only-input]")
            exit(2)
        }
        let action=args[1]
        let build=URL(fileURLWithPath:FileManager.default.currentDirectoryPath).appendingPathComponent("build")
        let data=URL(fileURLWithPath:args[2])
        let input:URL?=args.count==4 ? URL(fileURLWithPath:args[3]) : nil
        let lab=Lab(build:build,data:data)
        do {
            if action=="SELFTEST" || action=="CHECK" {try lab.prepare()}
            let lock=try LabLock(data)
            defer{withExtendedLifetime(lock){}}
            let log=data.appendingPathComponent("\(action.lowercased())-\(UUID().uuidString.prefix(8)).log")
            print("Serial: \(log.path)")
            let machine=try Machine(lab:lab,log:log,rootName:["PROBE","BOOT"].contains(action) ? "runtime.img":"setup.img",input:input,desktop:action=="BOOT")
            do {
                try await machine.boot()
                let hello=try await machine.request("HELLO")
                guard hello.hasPrefix("HR1 aarch64 4096 ipc-ok msh=42 ") else {throw TestError(hello)}
                print(hello)
                let reply=try await machine.request(action,timeout:1_800_000)
                print("\(action) \(reply)")
                if action=="BOOT",reply=="RESULT 0",let fd=machine.link?.fileDescriptor {
                    let shot=ScreenSize.fromEnvironment.width*ScreenSize.fromEnvironment.height*4 // HR_SIZE, else 1280 x 720
                    let raw=try await Task.detached {
                        let header=Array("FRAME\n".utf8)
                        guard header.withUnsafeBytes({write(fd,$0.baseAddress!,header.count)})==header.count else {throw TestError("frame request failed")}
                        var output=Data()
                        while output.count<shot{
                            var event=pollfd(fd:fd,events:Int16(POLLIN),revents:0)
                            guard poll(&event,1,3000)>0 else {throw TestError("frame timeout")}
                            var chunk=[UInt8](repeating:0,count:65536)
                            let n=chunk.withUnsafeMutableBytes{read(fd,$0.baseAddress!,$0.count)}
                            guard n>0 else {throw TestError("short frame")}
                            output.append(contentsOf:chunk.prefix(n))
                        }
                        return output
                    }.value
                    try raw.write(to:log.deletingPathExtension().appendingPathExtension("rgba"),options:.atomic)
                }
                try await machine.shutdown()
                guard reply=="RESULT 0" else {throw TestError("操作失败，串口日志已保留")}
            } catch {
                await machine.abort()
                throw error
            }
        } catch {
            print("Failed: \(error.localizedDescription) \(error)")
            exit(1)
        }
    }
}
