// Reads a QR code the way a phone does: code.swift PICTURE. Says what's in it, and whether it's the right way up.
import CoreImage
import Foundation
let picture = CIImage(contentsOf: URL(fileURLWithPath: CommandLine.arguments[1]))!
let finder = CIDetector(ofType: CIDetectorTypeQRCode, context: nil, options: [CIDetectorAccuracy: CIDetectorAccuracyHigh])!
for case let f as CIQRCodeFeature in finder.features(in: picture) {
    print(f.messageString ?? "?", f.topLeft.x < f.topRight.x - 50 && f.topLeft.y > f.bottomLeft.y + 50 ? "upright" : "turned")
}
