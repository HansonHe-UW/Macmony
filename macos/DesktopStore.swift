import Foundation
import Darwin

// A session never writes to the last saved image. Only a confirmed guest
// poweroff can publish a new generation via rename on the same APFS volume.
struct DesktopStore {
    let base:URL
    private let fm=FileManager.default
    var folder:URL {base.appendingPathComponent("desktop-v1")}
    var saved:URL {folder.appendingPathComponent("probe.img")}
    private var info:URL {folder.appendingPathComponent("source.json")}
    private var installed:URL {base.appendingPathComponent("matebook/verified.json")}
    var exists:Bool { fm.fileExists(atPath:saved.path) }
    func source() throws -> URL? {
        if !exists{return nil}
        guard try Data(contentsOf:info)==Data(contentsOf:installed) else {
            throw TestError("保存盘和当前固件实例不匹配，已保留原数据")
        }
        try Self.checkVolume(saved)
        return saved
    }
    static func checkVolume(_ url:URL) throws {
        let attr=try FileManager.default.attributesOfItem(atPath:url.path)
        guard attr[.type] as? FileAttributeType == .typeRegular,
              (attr[.size] as? NSNumber)?.int64Value == 32*1024*1024*1024 else {throw TestError("保存盘大小或类型不正确")}
        let file=try FileHandle(forReadingFrom:url)
        defer {try? file.close()}
        try file.seek(toOffset:1024)
        guard let header=try file.read(upToCount:1024),header.count==1024,
              header[56]==0x53,header[57]==0xef,header[58]==1,header[59]==0,
              header[96]&4==0 else {throw TestError("数据盘未正常卸载，已保留上一次保存")}
    }
    func publish(_ image:URL) throws {
        try Self.checkVolume(image)
        _=try source()
        try fm.createDirectory(at:folder,withIntermediateDirectories:true,attributes:[.posixPermissions:0o700])
        if !exists {try Data(contentsOf:installed).write(to:info,options:.atomic)}
        let file=try FileHandle(forWritingTo:image)
        try file.synchronize()
        try file.close()
        guard chmod(image.path,0o400)==0 else {throw TestError("无法保护保存盘")}
        if exists {
            let rollback=folder.appendingPathComponent("previous.img")
            let temp=folder.appendingPathComponent(".backup-"+UUID().uuidString)
            guard clonefile(saved.path,temp.path,0)==0 else {throw TestError("无法保留上一次保存")}
            guard rename(temp.path,rollback.path)==0 else {
                try? fm.removeItem(at:temp)
                throw TestError("无法保存回退副本")
            }
        }
        guard rename(image.path,saved.path)==0 else {throw TestError("保存未完成，旧保存盘仍然有效")}
        let dir=open(folder.path,O_DIRECTORY|O_RDONLY|O_CLOEXEC)
        if dir>=0{_ = fsync(dir);close(dir)}
    }
}
