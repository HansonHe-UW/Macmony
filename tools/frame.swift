// Convert the guest's own 1280 x 720 RGBA scanout to a lossless PNG.
// No desktop capture, screen recording permission or network access.
import CoreGraphics
import ImageIO
import Foundation
import UniformTypeIdentifiers
guard CommandLine.arguments.count==2 else {exit(2)}
let source=URL(fileURLWithPath:CommandLine.arguments[1])
let bytes=try Data(contentsOf:source)
let target=source.deletingPathExtension().appendingPathExtension("png")
guard bytes.count==1280*720*4, !FileManager.default.fileExists(atPath:target.path),
    let provider=CGDataProvider(data:bytes as CFData),
    let frame=CGImage(width:1280,height:720,bitsPerComponent:8,bitsPerPixel:32,bytesPerRow:1280*4,
        space:CGColorSpaceCreateDeviceRGB(),bitmapInfo:CGBitmapInfo(rawValue:CGImageAlphaInfo.noneSkipLast.rawValue),
        provider:provider,decode:nil,shouldInterpolate:false,intent:.defaultIntent),
    let dest=CGImageDestinationCreateWithURL(target as CFURL,UTType.png.identifier as CFString,1,nil) else {exit(3)}
CGImageDestinationAddImage(dest,frame,nil)
guard CGImageDestinationFinalize(dest) else {exit(4)}
print(target.path)
