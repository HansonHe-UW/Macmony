import Foundation
import Metal

// Build together with MetalDesktop.swift in one compilation unit so this
// test can inspect the diagnostic readback, without exposing it to the app.
extension MetalDesktop {
    func testLayers() throws {
        let width=input.width, height=input.height
        var frame=[UInt32](repeating:0,count:196)
        frame[0]=Self.magic
        frame[1]=13
        frame[2]=3
        // Solid blue background; half-opacity red 2x2 into a 4x4 region;
        // premultiplied green over those, clipped at the top of the screen.
        frame.replaceSubrange(4..<20,with:[0,0,0,0,0,0,UInt32(width),UInt32(height),0,0,0,0,1,255,0xff0000,1])
        frame.replaceSubrange(20..<36,with:[1024,4,3,2,2,0,4,4,1,0,2,2,1,128,0,0])
        frame.replaceSubrange(36..<52,with:[1032,4,2,2,4,UInt32.max,2,2,0,0,2,2,0,255,0,0])
        guard Self.valid(frame,sequence:13) else {throw TestError("valid packet rejected")}
        let invalid:[(Int,UInt32)]=[(0,0),(1,0),(2,0),(2,13),(20,1),(20,UInt32.max),(21,2),(22,0),(23,16500),(24,40000),(33,256),(51,5)]
        for (index,value) in invalid {
            var bad=frame;bad[index]=value
            precondition(!Self.valid(bad,sequence:13))
        }
        let p=buffer.contents().advanced(by:4096).bindMemory(to:UInt32.self,capacity:width*height)
        for i in 0..<16 {p[i]=0}
        for i in [1,2,5,6] {p[i]=0x000000ff}
        p[12]=0x80008000;p[13]=0x80008000
        rendered=12
        guard let reply=draw(frame),reply[3]==1,reply[2]==width*height else {throw TestError("no GPU result")}
        for y in 0..<height {
            for x in 0..<width {
                let want:UInt32=y==0 && (4...5).contains(x) ? 0xff40803f :
                    y<4 && (2...5).contains(x) ? 0xff80007f : 0xff0000ff
                guard p[y*width+x]==want else {throw TestError("pixel mismatch at \(x),\(y)")}
            }
        }
        print("PASS \(mode.rawValue) 3 layers \(width*height) pixels, pitch, crop, scale, clipping, opacity, premultiplied alpha, 12 invalid packets rejected")
    }
}
@main struct MetalLayerTest {
    static func main() throws {
        guard let gpu=MTLCreateSystemDefaultDevice() else {throw TestError("No Metal device")}
        for mode in [DesktopGraphics.metal,.metalFX] {
            let renderer=try MetalDesktop(device:gpu,size:ScreenSize.standard,mode:mode,diagnostic:true,trace:nil)
            try renderer.testLayers()
        }
    }
}
