// Translate a bounded set of the installed firmware's vkCmdDraw pipelines.
// No shader modules are embedded. Dynamic code from other apps is never compiled.
import Foundation
import Metal
import CryptoKit
import Virtualization

#if HR_DRAW
@_silgen_name("hr_translate_stage")
private func translateStage(_ bytes: UnsafeRawPointer, _ count: Int, _ vertex: Int32, _ fixed: Int32) -> UnsafeMutablePointer<CChar>?

final class VulkanDraws: NSObject, VZVirtioSocketListenerDelegate, @unchecked Sendable {
    let listener=VZVirtioSocketListener()
    private let device: MTLDevice
    private let commands: MTLCommandQueue
    private let sampling: MTLSamplerState
    private let slots=DispatchSemaphore(value:3)
    private let capture: URL?
    private let captureLock=NSLock()
    private var attempted=false
    init(_ gpu:MTLDevice,capture:URL?) throws {
        device=gpu
        self.capture=capture
        let sampler=MTLSamplerDescriptor()
        sampler.minFilter = .linear;sampler.magFilter = .linear
        sampler.sAddressMode = .clampToEdge;sampler.tAddressMode = .clampToEdge
        guard let q=gpu.makeCommandQueue(),let s=gpu.makeSamplerState(descriptor:sampler) else {
            throw TestError("Metal draw queue unavailable")
        }
        commands=q;sampling=s
        super.init()
        listener.delegate=self
    }
    func listener(_ listener:VZVirtioSocketListener,shouldAcceptNewConnection connection:VZVirtioSocketConnection,
                  from socketDevice:VZVirtioSocketDevice)->Bool {
        guard slots.wait(timeout:.now()) == .success else {return false}
        DispatchQueue.global(qos:.userInitiated).async { [self] in
            defer {connection.close();slots.signal()}
            serve(connection.fileDescriptor)
        }
        return true
    }
    // Shader identity pins the vertex layout, access bounds, constants,
    // sampler slots and render target expected by this translation.
    private static let allow = [
        1: ["1dfc5df5ff48813825179e46ad2a7383124adf5ba5477aca3bd88be72699cc6b",
            "b1842b982d7622eb3fa6ad554894ecb8f0853ec3ec097c9a83b63782566b0c18"],
        2: ["35b1f1f8d51544c92ae35f98b49dc5a81629e9b48529638609b047ee81ce856e",
            "eadc1993482b711c86dc9120685df7d4de8c76165a06d6251c51038b384cbc8f"],
        3: ["1dfc5df5ff48813825179e46ad2a7383124adf5ba5477aca3bd88be72699cc6b",
            "80fa9fb815189df1087e5886508fb6d6941c7deedae66ec80644478d5606bf13"],
        4: ["1dfc5df5ff48813825179e46ad2a7383124adf5ba5477aca3bd88be72699cc6b",
            "faaede98cdb8ed296967b8ad6ed0561f467cfcd77b1c8fb1e652ffdb66e8129f"],
        5: ["abe48ff6f007ffb31d6c56e4fe847169d57e321d0a1842f6d3bd4d0a4ccd8eb2",
            "014eba0b998906f3716bde9bb382ea67974a221c49de464ad4a1db6d0578e90b"],
        6: ["abe48ff6f007ffb31d6c56e4fe847169d57e321d0a1842f6d3bd4d0a4ccd8eb2",
            "d9f2fa35f6a765b4aeef392a3b09fb3dfcbd0dbb6cdb3804fef7c9d962114c15"]
    ]
    private func compile(_ data:Data, hash:String, vertex:Bool, fixed:Bool = false) throws -> MTLFunction {
        guard SHA256.hash(data:data).map({String(format:"%02x",$0)}).joined()==hash,
              let source=data.withUnsafeBytes({translateStage($0.baseAddress!,data.count,vertex ? 1:0,fixed ? 1:0)}) else {
            throw TestError("Unknown shader or unsupported SPIR-V")
        }
        defer {free(source)}
        let options=MTLCompileOptions()
        options.mathMode = .safe
        let library=try device.makeLibrary(source:String(cString:source),options:options)
        guard let function=library.makeFunction(name:"main0") else {throw TestError("No entry point")}
        return function
    }
    private func pipeline(_ kind:Int, _ vs:Data, _ fs:Data, fixed:Bool) throws -> MTLRenderPipelineState {
        guard let hashes=Self.allow[kind] else {throw TestError("Unsupported pipeline")}
        let p=MTLRenderPipelineDescriptor()
        p.label="OHOS Vulkan draw \(kind)"
        p.vertexFunction=try compile(vs,hash:hashes[0],vertex:true)
        p.fragmentFunction=try compile(fs,hash:hashes[1],vertex:false,fixed:fixed && kind<=3)
        let vd=MTLVertexDescriptor()
        vd.attributes[0].bufferIndex=12;vd.attributes[0].format = .uint
        vd.layouts[12].stride=4
        p.vertexDescriptor=vd
        p.colorAttachments[0].pixelFormat = .rgba8Unorm
        if kind>=4 {
            let a=p.colorAttachments[0]!
            a.isBlendingEnabled=true
            a.sourceRGBBlendFactor = .one;a.sourceAlphaBlendFactor = .one
            a.destinationRGBBlendFactor = .oneMinusSourceAlpha;a.destinationAlphaBlendFactor = .oneMinusSourceAlpha
        }
        return try device.makeRenderPipelineState(descriptor:p)
    }
    private func transfer(_ fd:Int32,_ address:UnsafeMutableRawPointer,_ length:Int,write:Bool=false)->Bool {
        var pos=0
        while pos<length {
            let p=address.advanced(by:pos)
            let n=write ? Darwin.send(fd,p,length-pos,0):Darwin.read(fd,p,length-pos)
            if n<0 && errno==EINTR {continue}
            if n<=0{return false}
            pos+=n
        }
        return true
    }
    private func serve(_ fd:Int32){
        var on:Int32=1
        guard setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&on,4)==0 else {return}
        var pipelines=[Int:MTLRenderPipelineState]()
        var header=[UInt32](repeating:0,count:32)
        guard let memory=device.makeBuffer(length:4<<20,options:.storageModeShared) else {return}
        var textures=[UInt64:MTLTexture]()
        var resident=[Int:MTLTexture]()
        var done=0,batches=0,cacheBytes=0
        func texture(_ w:Int,_ h:Int,slot:Int)->MTLTexture? {
            let key=UInt64(w)<<32 | UInt64(h)<<8 | UInt64(slot)
            if let t=textures[key] {return t}
            let desc=MTLTextureDescriptor.texture2DDescriptor(pixelFormat:.rgba8Unorm,width:w,height:h,mipmapped:false)
            desc.storageMode = .shared
            desc.usage=slot==0 ? .shaderRead:[.renderTarget,.shaderRead]
            guard let t=device.makeTexture(descriptor:desc) else {return nil}
            let bytes=w*h*4
            if textures.count>=48 || cacheBytes+bytes>24<<20 {
                textures.removeAll(keepingCapacity:true);cacheBytes=0
            }
            textures[key]=t;cacheBytes+=bytes
            return t
        }

        func encode(_ cmd:MTLCommandBuffer,_ header:[UInt32],offset:Int,slot:Int,prior:MTLTexture?,residentSlot:Int,skip:Bool) -> MTLTexture? {
            let h=header.map(Int.init),kind=Int(header[1])
            let size=h[2],sw=h[3],sh=h[4],w=h[5],height=h[6],iid=h[7]
            guard h[0]==0x31445248,let pipeline=pipelines[kind],(128...memory.length).contains(size),
                  [sw,sh,w,height].allSatisfy({(1...4096).contains($0)}),sw*sh<=1024*1024,iid<4096 else {return nil}
            let p=memory.contents().advanced(by:offset)
            func uint(_ offset:Int)->Int {Int(p.load(fromByteOffset:offset,as:UInt32.self))}
            func valid(_ offset:Int,_ n:Int)->Bool {offset>=128 && offset%16==0 && offset+n<=size}
            guard w*height<=262144, valid(h[8],24),valid(h[9],80*(iid+1)),valid(h[12],48),
                  kind>=5 || valid(h[13],kind==2 ? 48:kind==1 ? 8:4),
                  kind>=5 || kind==2 || valid(h[14],48),
                  valid(h[15],prior == nil ? sw*sh*4+(kind>=5 ? w*height*4:0):0) else {return nil}
            for i in 0..<6 where uint(h[8]+4*i)&65535 >= 4 {return nil}
            let shape=h[9]+iid*80
            let matrix=uint(shape+4),data=uint(shape+8)
            guard valid(h[10],(matrix+1)*48),valid(h[11],(data+1)*48) else {return nil}
            let inverse=uint(h[11]+data*48+12)
            guard inverse==Int(UInt32.max) || valid(h[10],(inverse+1)*48) else {return nil}
            guard let dst=texture(w,height,slot:slot) else {return nil}
            let source:MTLTexture
            if let prior {
                guard prior.width==sw, prior.height==sh,kind<=3 else {return nil}
                source=prior
            }else if skip {
                // The skipped region in the packet is padding, not pixel data.
                // Keep these four sources alive even if the scratch pool resets.
                guard residentSlot>0,let first=resident[residentSlot],
                      first.width==sw,first.height==sh else {return nil}
                source=first
            }else{
                guard let first=texture(sw,sh,slot:residentSlot==0 ? 0:16+residentSlot) else {return nil}
                first.replace(region:MTLRegionMake2D(0,0,sw,sh),mipmapLevel:0,
                              withBytes:p.advanced(by:h[15]),bytesPerRow:4*sw)
                if residentSlot>0 {resident[residentSlot]=first}
                source=first
            }
            let sx=h[29], sy=h[30],vw=h[31]&65535,vh=h[31]>>16
            guard vw<=4096,vh<=4096,sx+w<=vw,sy+height<=vh else {return nil}
            let rp=MTLRenderPassDescriptor()
            rp.colorAttachments[0].texture=dst
            if kind>=5 {
                dst.replace(region:MTLRegionMake2D(0,0,w,height),mipmapLevel:0,
                            withBytes:p.advanced(by:h[15]+sw*sh*4),bytesPerRow:4*w)
            }
            rp.colorAttachments[0].loadAction = kind>=5 ? .load : .clear
            rp.colorAttachments[0].storeAction = .store
            let clear=header[24..<28].map{Double(Float(bitPattern:$0))}
            guard clear.allSatisfy({$0.isFinite}) else {return nil}
            rp.colorAttachments[0].clearColor=MTLClearColorMake(clear[0],clear[1],clear[2],clear[3])
            guard let enc=cmd.makeRenderCommandEncoder(descriptor:rp) else {return nil}
            enc.label="Vulkan triangle list / translated vertex + fragment"
            enc.setRenderPipelineState(pipeline)
            enc.setVertexBuffer(memory,offset:offset+h[8],index:12)
            for i in 0...2 {enc.setVertexBuffer(memory,offset:offset+h[9+i],index:i)}
            header.withUnsafeBytes {enc.setVertexBytes($0.baseAddress!.advanced(by:64),length:32,index:3)}
            enc.setVertexBuffer(memory,offset:offset+h[12],index:4)
            if kind<5 {
                enc.setFragmentBuffer(memory,offset:offset+h[13],index:5)
                if kind != 2 {enc.setFragmentBuffer(memory,offset:offset+h[14],index:6)}
            }
            enc.setViewport(MTLViewport(originX:-Double(sx),originY:-Double(sy),width:Double(vw),
                                        height:Double(vh),znear:0,zfar:1))
            enc.setFragmentTexture(source,index:0)
            enc.setFragmentSamplerState(sampling,index:0)
            enc.drawPrimitives(type:.triangle,vertexStart:0,vertexCount:6,instanceCount:1,baseInstance:iid)
            enc.endEncoding()
            return dst
        }

        // One aligned upload. Constants live at distinct offsets for the
        // lifetime of the command buffer; intermediate images stay on Metal.
        while header.withUnsafeMutableBytes({transfer(fd,$0.baseAddress!,128)}) {
            let ok:Bool=autoreleasepool {
                let h=header.map(Int.init)
                let kind=h[1]
                if h[0]==0x31535248 {
                    guard Self.allow[kind] != nil,pipelines[kind]==nil,(1...16384).contains(h[2]),(1...16384).contains(h[3]) else {return false}
                    var vs=Data(count:h[2]),fs=Data(count:h[3])
                    guard vs.withUnsafeMutableBytes({transfer(fd,$0.baseAddress!,h[2])}),
                          fs.withUnsafeMutableBytes({transfer(fd,$0.baseAddress!,h[3])}) else {return false}
                    do {pipelines[kind]=try pipeline(kind,vs,fs,fixed:h[4]==1)}
                    catch {print("VKDRAW pipeline rejected",kind,error.localizedDescription.prefix(120));return false}
                    print("VKDRAW translated SPIR-V pair=\(kind) GPU=\(device.name)")
                    var result:UInt32=0x31535248
                    return transfer(fd,&result,4,write:true)
                }
                let batch=h[0]==0x32425248
                let n=batch ? h[1]:1
                let size=h[2]
                guard (batch ? n==6||n==7 : h[0]==0x31445248),
                      (128...memory.length).contains(size) else {return false}
                let p=memory.contents()
                let residentSlot=batch ? h[24]:0
                let skip=batch && h[26]>0
                guard residentSlot<=4 else {return false}
                if skip {
                    guard residentSlot>0,h[25]>=256,h[25]+h[26]<=size,
                          transfer(fd,p.advanced(by:128),h[25]-128),
                          transfer(fd,p.advanced(by:h[25]+h[26]),size-h[25]-h[26]) else {return false}
                    memset(p.advanced(by:h[25]),0,h[26])
                } else if !transfer(fd,p.advanced(by:128),size-128) {return false}
                let mask=batch ? h[5]:1
                let check=batch ? h[4]:h[28]
                guard mask>0,mask<(1<<n),mask & (1<<(n-1)) != 0,check<=1,
                      check==0 || mask==(1<<n)-1 else {return false}
                var capturing=false
                let manager=MTLCaptureManager.shared()
                if let capture,done>=20,check==0,captureLock.withLock({if attempted{return false};attempted=true;return true}){
                    let descriptor=MTLCaptureDescriptor()
                    descriptor.captureObject=commands;descriptor.destination = .gpuTraceDocument;descriptor.outputURL=capture
                    do {try manager.startCapture(with:descriptor);capturing=true}
                    catch {print("VKDRAW capture unavailable",error.localizedDescription)}
                }
                defer {if capturing {manager.stopCapture()}}
                guard let cmd=commands.makeCommandBuffer() else {return false}
                cmd.label="HarmonyOS vkCmdDraw → Metal (\(n) passes)"
                var outputs=[MTLTexture]()
                var lastEnd=128,totalBytes=0,returned=0
                for i in 0..<n {
                    let base=batch ? h[8+i]:0
                    var d=header
                    if batch{
                        guard base>=lastEnd,base%16==0,base+128<=size else {return false}
                        d=Array(UnsafeBufferPointer(start:p.advanced(by:base).assumingMemoryBound(to:UInt32.self),count:32))
                        guard d[1]==(i==n-1 ? 3:i==5 ? 2:1),d[28]==h[4] else {return false}
                    }
                    if i==0 && residentSlot>0 {
                        guard d[3]<=4096,d[4]<=4096,d[3]*d[4]<=262144 else {return false}
                        if skip && (h[25] != base+Int(d[15]) || h[26] != Int(d[3]*d[4])*4) {return false}
                    }
                    let length=Int(i==0 ? d[2]:d[15])
                    guard length>=128,base+length<=size else {return false}
                    lastEnd=base+length
                    d[2]=UInt32(length)
                    guard let t=encode(cmd,d,offset:base,slot:i+1,prior:outputs.last,residentSlot:residentSlot,skip:skip && i==0) else {return false}
                    outputs.append(t)
                    totalBytes+=t.width*t.height*4
                    guard totalBytes<=1<<20 else {return false}
                    if mask&(1<<i) != 0 {returned+=t.width*t.height*4}
                }
                guard !batch || returned==h[3] else {return false}
                cmd.commit();cmd.waitUntilCompleted()
                guard cmd.status == .completed else {return false}
                let us=UInt32(clamping:Int(max(0,cmd.gpuEndTime-cmd.gpuStartTime)*1e6))
                var out=0
                for (i,t) in outputs.enumerated() where mask & (1<<i) != 0 {
                    t.getBytes(p.advanced(by:out),bytesPerRow:t.width*4,from:MTLRegionMake2D(0,0,t.width,t.height),mipmapLevel:0)
                    out+=t.width*t.height*4
                }
                done+=n
                if batch {batches+=1}
                if capturing || done<=7 || (batch && (batches<=2 || batches%100==0)) {
                    print("VKDRAW \(device.name) draws=\(done) batches=\(batches) passes=\(n) gpuUs=\(us) captured=\(capturing)")
                }
                var ack:[UInt32]=batch ? [header[0],UInt32(n),UInt32(out),us]:[header[0],us]
                let count=ack.count*4
                return ack.withUnsafeMutableBytes({transfer(fd,$0.baseAddress!,count,write:true)}) && transfer(fd,p,out,write:true)
            }
            if !ok {return}
        }
    }
}
#endif
