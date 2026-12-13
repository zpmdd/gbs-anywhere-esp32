// Pack the two existing app cutouts as RGB565 with a transparent key and two
// prefiltered levels. Run on macOS with the machine, grinder and output paths.
import Foundation
import CoreGraphics
import ImageIO

let args = CommandLine.arguments
precondition(args.count == 4, "pack_mosaico_art.swift mini.png grinder.png mosaico.rgb")
var data = Data()
for (path, width, height) in [(args[1],344,344),(args[2],146,374),(args[1],160,160),(args[2],66,170)] {
    let input = CGImageSourceCreateWithURL(URL(fileURLWithPath:path) as CFURL, nil)!
    let image = CGImageSourceCreateImageAtIndex(input, 0, nil)!
    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    let ctx = CGContext(data:nil, width:width, height:height, bitsPerComponent:8, bytesPerRow:width*4,
                        space:space, bitmapInfo:CGImageAlphaInfo.premultipliedLast.rawValue)!
    ctx.interpolationQuality = .high
    ctx.draw(image,in:CGRect(x:0,y:0,width:width,height:height))
    let bytes = ctx.data!.assumingMemoryBound(to:UInt8.self)
    for i in stride(from:0,to:width*height*4,by:4) {
        let a = Int(bytes[i+3])
        var value: UInt16 = 0
        if a > 8 {
            // Use the midtone of the blue backlight as the matte at soft edges.
            func channel(_ n:Int,_ matte:Int,_ tint:Int) -> Int {
                (Int(bytes[i+n])*238 + a*tint/15 + (255-a)*matte)/255
            }
            let r = channel(0,39,74), g = channel(1,63,128), b = channel(2,97,212)
            value = max(1, UInt16((r>>3)<<11 | (g>>2)<<5 | (b>>3)))
        }
        data.append(UInt8(truncatingIfNeeded:value))
        data.append(UInt8(value >> 8))
    }
}
try data.write(to:URL(fileURLWithPath:args[3]), options:.atomic)
