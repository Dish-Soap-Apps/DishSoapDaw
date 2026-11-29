import CoreGraphics
import Foundation

if CommandLine.arguments.count == 2, CommandLine.arguments[1] == "--windows" {
    let options: CGWindowListOption = [.optionAll]
    let windows = CGWindowListCopyWindowInfo(options, kCGNullWindowID) as? [[String: Any]] ?? []
    for window in windows where window[kCGWindowOwnerName as String] as? String == "Dish Soap" {
        let number = window[kCGWindowNumber as String] as? Int ?? 0
        let title = window[kCGWindowName as String] as? String ?? ""
        let bounds = window[kCGWindowBounds as String] as? [String: Any] ?? [:]
        print("\(number)|\(title)|\(bounds)")
    }
    exit(0)
}

guard CommandLine.arguments.count == 6,
      let startX = Double(CommandLine.arguments[1]),
      let startY = Double(CommandLine.arguments[2]),
      let endX = Double(CommandLine.arguments[3]),
      let endY = Double(CommandLine.arguments[4]),
      let duration = Double(CommandLine.arguments[5]), duration > 0 else {
    FileHandle.standardError.write(
        Data("usage: MacPointerDrag startX startY endX endY durationSeconds\n".utf8))
    exit(2)
}

let start = CGPoint(x: startX, y: startY)
let end = CGPoint(x: endX, y: endY)
let steps = max(2, Int(duration * 60.0))

func post(_ type: CGEventType, at point: CGPoint) {
    guard let event = CGEvent(mouseEventSource: nil, mouseType: type,
                              mouseCursorPosition: point, mouseButton: .left) else {
        exit(3)
    }
    event.post(tap: .cghidEventTap)
}

post(.mouseMoved, at: start)
Thread.sleep(forTimeInterval: 0.08)
post(.leftMouseDown, at: start)
for step in 1...steps {
    let amount = Double(step) / Double(steps)
    let point = CGPoint(x: start.x + (end.x - start.x) * amount,
                        y: start.y + (end.y - start.y) * amount)
    post(.leftMouseDragged, at: point)
    Thread.sleep(forTimeInterval: duration / Double(steps))
}
post(.leftMouseUp, at: end)
