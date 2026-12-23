// draws the app icon
// swift tools/icon.swift resources/AppIcon.icns
import AppKit

func rgb(_ hex: Int, _ a: CGFloat = 1) -> CGColor {
    CGColor(srgbRed: CGFloat(hex >> 16 & 255) / 255, green: CGFloat(hex >> 8 & 255) / 255, blue: CGFloat(hex & 255) / 255, alpha: a)
}
func point(_ x: CGFloat, _ y: CGFloat) -> CGPoint { CGPoint(x: x, y: y) }
func gradient(_ a: Int, _ b: Int) -> CGGradient {
    CGGradient(colorsSpace: CGColorSpace(name: CGColorSpace.sRGB), colors: [rgb(a), rgb(b)] as CFArray, locations: [0, 1])!
}

// apple without a bite so it looks like cider
func apple() -> CGPath {
    let p = CGMutablePath()
    func side(_ s: CGFloat) -> (CGFloat, CGFloat) -> CGPoint { { x, y in point(512 + s * x, y) } }
    let r = side(1), l = side(-1)
    p.move(to: r(0, 640))
    p.addCurve(to: r(270, 510), control1: r(100, 730), control2: r(270, 700))
    p.addCurve(to: r(105, 222), control1: r(270, 370), control2: r(195, 222))
    p.addCurve(to: r(0, 246), control1: r(65, 222), control2: r(40, 246))
    p.addCurve(to: l(105, 222), control1: l(40, 246), control2: l(65, 222))
    p.addCurve(to: l(270, 510), control1: l(195, 222), control2: l(270, 370))
    p.addCurve(to: r(0, 640), control1: l(270, 700), control2: l(100, 730))
    p.closeSubpath()
    return p
}

func draw(_ c: CGContext) {
    let back = CGPath(roundedRect: CGRect(x: 100, y: 100, width: 824, height: 824), cornerWidth: 186, cornerHeight: 186, transform: nil)
    c.saveGState()
    c.setShadow(offset: CGSize(width: 0, height: -10), blur: 24, color: rgb(0, 0.35))
    c.addPath(back); c.setFillColor(rgb(0x2a1420)); c.fillPath()
    c.restoreGState()
    c.saveGState()
    c.addPath(back); c.clip()
    c.drawLinearGradient(gradient(0x4b2138, 0x1c0e1a), start: point(512, 924), end: point(512, 100), options: [])
    c.drawRadialGradient(CGGradient(colorsSpace: nil, colors: [rgb(0xff9a3c, 0.38), rgb(0xff9a3c, 0)] as CFArray, locations: [0, 1])!,
                         startCenter: point(512, 470), startRadius: 0, endCenter: point(512, 470), endRadius: 430, options: [])
    c.restoreGState()

    // tiles split like dwindle does
    let gap: CGFloat = 20
    let tiles: [(CGRect, Int, Int)] = [
        (CGRect(x: 200, y: 180, width: 300, height: 560), 0xffc24d, 0xf0672b),
        (CGRect(x: 500 + gap, y: 470, width: 300, height: 280), 0xffa53f, 0xf4552f),
        (CGRect(x: 500 + gap, y: 180, width: 128, height: 290 - gap), 0xfb7a33, 0xd9342f),
        (CGRect(x: 648 + gap, y: 330 + gap / 2, width: 200, height: 140 - gap * 1.5), 0xf2542f, 0xcf2c35),
        (CGRect(x: 648 + gap, y: 180, width: 200, height: 150 - gap / 2), 0xd93434, 0xa81f3c),
    ]
    let shape = apple()
    for (box, from, to) in tiles {
        let tile = shape.intersection(CGPath(roundedRect: box, cornerWidth: 26, cornerHeight: 26, transform: nil))
        let b = tile.boundingBoxOfPath
        c.saveGState()
        c.addPath(tile); c.clip()
        c.drawLinearGradient(gradient(from, to), start: point(b.midX, b.maxY), end: point(b.midX, b.minY), options: [])
        c.restoreGState()
        c.saveGState() // light along the edge
        c.addPath(tile); c.clip()
        c.addPath(tile); c.setStrokeColor(rgb(0xffffff, 0.28)); c.setLineWidth(8); c.strokePath()
        c.restoreGState()
    }

    let stem = CGMutablePath()
    stem.move(to: point(512, 640))
    stem.addCurve(to: point(536, 762), control1: point(508, 690), control2: point(518, 734))
    c.addPath(stem); c.setStrokeColor(rgb(0xc98a5a)); c.setLineWidth(26); c.setLineCap(.round); c.strokePath()
    let leaf = CGMutablePath()
    leaf.move(to: point(552, 700))
    leaf.addCurve(to: point(724, 818), control1: point(574, 780), control2: point(650, 800))
    leaf.addCurve(to: point(552, 700), control1: point(700, 744), control2: point(626, 706))
    c.saveGState()
    c.addPath(leaf); c.clip()
    c.drawLinearGradient(gradient(0xb9e769, 0x4fae5a), start: point(700, 800), end: point(560, 700), options: [.drawsBeforeStartLocation, .drawsAfterEndLocation])
    c.restoreGState()
}

func png(_ size: Int) -> Data {
    let c = CGContext(data: nil, width: size, height: size, bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    c.interpolationQuality = .high
    c.scaleBy(x: CGFloat(size) / 1024, y: CGFloat(size) / 1024)
    draw(c)
    return NSBitmapImageRep(cgImage: c.makeImage()!).representation(using: .png, properties: [:])!
}

let out = CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "AppIcon.icns"
let set = FileManager.default.temporaryDirectory.appendingPathComponent("hyprcider-\(getpid()).iconset")
try FileManager.default.createDirectory(at: set, withIntermediateDirectories: true)
for s in [16, 32, 128, 256, 512] {
    try png(s).write(to: set.appendingPathComponent("icon_\(s)x\(s).png"))
    try png(s * 2).write(to: set.appendingPathComponent("icon_\(s)x\(s)@2x.png"))
}
let run = Process()
run.executableURL = URL(fileURLWithPath: "/usr/bin/iconutil")
run.arguments = ["-c", "icns", set.path, "-o", out]
try run.run()
run.waitUntilExit()
try FileManager.default.removeItem(at: set)
exit(run.terminationStatus)
