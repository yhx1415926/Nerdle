import SwiftUI
import NerdleKit
import AppKit

enum Palette {
    static let background = Color(hex:0xF5F6F2)
    static let sidebar = Color(hex:0xEBEFE8)
    static let ink = Color(hex:0x223C32)
    static let secondary = Color(hex:0x64756C)
    static let sage = Color(hex:0x39725B)
    static let sageLight = Color(hex:0xE4EFE6)
    static let purple = Color(hex:0x886499)
    static let purpleLight = Color(hex:0xEEE7F1)
    static let border = Color(hex:0xDCE3D9)
    static let empty = Color(hex:0xF1F3ED)
    static let absent = Color(hex:0xDEE4DF)
    static let amber = Color(hex:0x996628)
    static let forest = Color(hex:0x203F34)
}
private struct CompactLayoutKey: EnvironmentKey { static let defaultValue = false }
extension EnvironmentValues {
    var compactLayout: Bool {
        get { self[CompactLayoutKey.self] }
        set { self[CompactLayoutKey.self] = newValue }
    }
}
extension Color {
    init(hex: UInt32) { self.init(.sRGB,red:Double((hex>>16)&255)/255,green:Double((hex>>8)&255)/255,blue:Double(hex&255)/255,opacity:1) }
}
extension String {
    var equationDisplay: String { replacingOccurrences(of:"*",with:"×").replacingOccurrences(of:"/",with:"÷").replacingOccurrences(of:"-",with:"−") }
}
struct Paper<Content:View>: View {
    var padding: CGFloat = 24
    @ViewBuilder var content: () -> Content
    var body: some View { content().padding(padding).background(.white,in:RoundedRectangle(cornerRadius:20)).overlay(RoundedRectangle(cornerRadius:20).stroke(Palette.border.opacity(0.8),lineWidth:1)).shadow(color:Palette.ink.opacity(0.025),radius:14,x:0,y:5) }
}
struct PrimaryStyle: ButtonStyle {
    @Environment(\.isEnabled) private var enabled
    var secondary = false
    func makeBody(configuration: Configuration) -> some View {
        configuration.label.font(.system(size:14,weight:.semibold)).padding(.horizontal,18).padding(.vertical,12)
            .foregroundStyle(secondary ? Palette.ink:.white).background(secondary ? Palette.sageLight:Palette.sage,in:RoundedRectangle(cornerRadius:10))
            .opacity(!enabled ? 0.42:configuration.isPressed ? 0.76:1).contentShape(RoundedRectangle(cornerRadius:10))
    }
}
struct Chip: View {
    let text: String
    var color: Color = Palette.sage
    var body: some View { Text(text).font(.system(size:11,weight:.semibold)).foregroundStyle(color).padding(.horizontal,9).padding(.vertical,5).background(color.opacity(0.1),in:Capsule()) }
}
struct PageTitle<Actions:View>: View {
    let title: String
    let subtitle: String
    @ViewBuilder var actions: () -> Actions
    var body: some View { HStack(alignment:.center) { VStack(alignment:.leading,spacing:9) { Text(title).font(.system(size:30,weight:.bold));Text(subtitle).font(.system(size:13)).foregroundStyle(Palette.secondary) };Spacer(minLength:20);actions() }.padding(.bottom,26) }
}
struct Tile: View {
    var character: String = ""
    var color: Int? = nil
    var selected = false
    var size: CGFloat = 48
    private var fill: Color { color == 2 ? Palette.sage : color == 1 ? Palette.purple : color == 0 ? Palette.absent : character.isEmpty ? Palette.empty:.white }
    var body: some View {
        Text(character.equationDisplay).font(.system(size:size*0.42,weight:.semibold,design:.rounded)).frame(width:size,height:size)
            .foregroundStyle(color == 1 || color == 2 ? .white:Palette.ink)
            .background(fill,in:RoundedRectangle(cornerRadius:9))
            .overlay(RoundedRectangle(cornerRadius:9).stroke(selected ? Palette.sage:color == nil ? Palette.border:.clear,lineWidth:selected ? 2:1))
            .overlay(alignment:.bottom) { if selected { Capsule().fill(Palette.sage).frame(width:12,height:3).padding(.bottom,4) } }
            .accessibilityElement(children:.ignore)
            .accessibilityLabel("\(character.isEmpty ? "空格":character)，\(color == 2 ? "绿色，位置正确":color == 1 ? "紫色，位置不对":color == 0 ? "灰色，字符不存在":"待输入")")
    }
}
struct EquationBoard: View {
    let length: Int
    let rows: [FeedbackRow]
    var draft = ""
    var draftColors: [Int]? = nil
    var cursor: Int? = nil
    var rowCount = 6
    var size: CGFloat = 48
    var onTile: ((Int)->Void)?
    var body: some View {
        let hasDraft = !draft.isEmpty || draftColors != nil || (cursor ?? -1) >= 0
        let first = max(0,rows.count-(hasDraft ? rowCount-1:rowCount))
        VStack(spacing:8) {
            ForEach(0..<rowCount,id:\.self) { offset in
                let r = first+offset
                let chars = Array(r < rows.count ? rows[r].equation : r == rows.count ? draft:"")
                HStack(spacing:7) {
                    ForEach(0..<length,id:\.self) { i in
                        let c: Int? = r < rows.count ? rows[r].colors[safe:i] : r == rows.count ? draftColors?[safe:i] : nil
                        Tile(character:i < chars.count ? String(chars[i]):"",color:c,selected:r == rows.count && i == (cursor ?? chars.count),size:size)
                            .onTapGesture { if r == rows.count { onTile?(i) } }
                            .accessibilityAddTraits(r == rows.count && onTile != nil ? .isButton : [])
                            .accessibilityAction { if r == rows.count { onTile?(i) } }
                    }
                }.overlay(alignment:.leading) { Text("\(r+1)").font(.system(size:11,weight:.medium,design:.monospaced)).foregroundStyle(r == rows.count ? Palette.sage:Palette.secondary).frame(width:14).offset(x:-23) }
            }
        }
    }
}
extension Collection {
    subscript(safe index: Index) -> Element? { indices.contains(index) ? self[index]:nil }
}
struct Metric: View {
    let title: String
    let value: String
    var color: Color = Palette.ink
    var body: some View { VStack(alignment:.leading,spacing:9) { Text(title).font(.system(size:12)).foregroundStyle(Palette.secondary);Text(value).font(.system(size:24,weight:.semibold,design:.rounded)).monospacedDigit().foregroundStyle(color) }.frame(maxWidth:.infinity,alignment:.leading) }
}
struct EmptyState: View {
    let icon: String
    let title: String
    let detail: String
    var body: some View { VStack(spacing:16) { Image(systemName:icon).font(.system(size:34,weight:.light)).foregroundStyle(Palette.sage);Text(title).font(.system(size:20,weight:.semibold));Text(detail).font(.system(size:14)).foregroundStyle(Palette.secondary).multilineTextAlignment(.center).frame(maxWidth:440) }.frame(maxWidth:.infinity,minHeight:280) }
}
struct AdviceTable: View {
    let suggestions: [Suggestion]
    let recommended: String?
    var fill: ((String)->Void)?
    var body: some View {
        VStack(spacing:0) {
            HStack(spacing:8) { Text("推荐等式").frame(maxWidth:.infinity,alignment:.leading);Text("信息量").frame(width:52,alignment:.trailing);Text("猜中率").frame(width:58,alignment:.trailing);Text("期望步数").frame(width:64,alignment:.trailing) }.font(.system(size:11)).foregroundStyle(Palette.secondary).padding(.horizontal,8).padding(.bottom,14)
            ForEach(suggestions) { s in
                Button { fill?(s.equation) } label: {
                    HStack(spacing:8) {
                        Text(s.equation.equationDisplay).font(.system(size:14,weight:s.equation == recommended ? .semibold:.medium,design:.monospaced)).frame(maxWidth:.infinity,alignment:.leading)
                        Text(s.entropy,format:.number.precision(.fractionLength(2))).frame(width:52,alignment:.trailing)
                        Text(s.pWin,format:.percent.precision(.fractionLength(1))).frame(width:58,alignment:.trailing)
                        Text(s.expected,format:.number.precision(.fractionLength(3))).frame(width:64,alignment:.trailing)
                    }.font(.system(size:12)).monospacedDigit().foregroundStyle(s.equation == recommended ? Palette.sage:Palette.ink).padding(.vertical,12).padding(.horizontal,8).background(s.equation == recommended ? Palette.sageLight.opacity(0.7):.clear,in:RoundedRectangle(cornerRadius:8))
                }.buttonStyle(.plain)
            }
        }
    }
}
struct GameKeyboard: View {
    let colors: [Character:Int]
    let disabled: Bool
    let action: (String)->Void
    var body: some View {
        VStack(spacing:8) {
            HStack(spacing:7) { ForEach(Array("1234567890"),id:\.self) { c in key(String(c),width:48) } }
            HStack(spacing:7) { ForEach(["+","-","*","/","="],id:\.self) { c in key(c,width:48) };key("delete",width:76);key("enter",width:90) }
        }.disabled(disabled)
    }
    func key(_ text: String, width: CGFloat) -> some View {
        let color = text.count == 1 ? colors[Character(text)] : nil
        return Button { action(text) } label: {
            Group { if text == "delete" { Image(systemName:"delete.left") } else if text == "enter" { Text("提交").font(.system(size:14,weight:.semibold)) } else { Text(text.equationDisplay).font(.system(size:19,weight:.semibold,design:.rounded)) } }
                .frame(width:width,height:44).foregroundStyle(text == "enter" || color == 2 || color == 1 ? .white:Palette.ink)
                .background(text == "enter" ? Palette.sage : color == 2 ? Palette.sage : color == 1 ? Palette.purple : color == 0 ? Palette.absent:Palette.empty,in:RoundedRectangle(cornerRadius:9))
                .overlay(RoundedRectangle(cornerRadius:9).stroke(Palette.border.opacity(0.6),lineWidth:1))
        }.buttonStyle(.plain).accessibilityLabel(text == "delete" ? "删除":text == "enter" ? "提交":text.equationDisplay)
    }
}
struct KeyCapture: NSViewRepresentable {
    /// 页面要接管的字母快捷键（小写，不带修饰键），例如 ["r"]；其余字母照常交给系统。
    var letters: Set<Character> = []
    let handler: (String)->Void
    func makeNSView(context: Context) -> CaptureView { let v = CaptureView();v.handler = handler;v.letters = letters;return v }
    func updateNSView(_ view: CaptureView,context: Context) { view.handler = handler;view.letters = letters }
    final class CaptureView: NSView {
        var handler: ((String)->Void)?
        var letters: Set<Character> = []
        var monitor: Any?
        override func viewDidMoveToWindow() {
            if let monitor { NSEvent.removeMonitor(monitor);self.monitor = nil }
            guard window != nil else { return }
            monitor = NSEvent.addLocalMonitorForEvents(matching:.keyDown) { [weak self] event in
                guard let self,self.window?.isKeyWindow == true,self.window?.attachedSheet == nil,!(self.window?.firstResponder is NSTextView) else { return event }
                if event.modifierFlags.contains(.command) {
                    if event.charactersIgnoringModifiers?.lowercased() == "v",!event.modifierFlags.contains(.shift) { self.handler?("paste");return nil }
                    return event
                }
                if event.modifierFlags.contains(.control) {
                    if event.charactersIgnoringModifiers?.lowercased() == "u" { self.handler?("clear");return nil }
                    return event
                }
                let navigation: [UInt16:String] = [51:"delete",117:"forwardDelete",123:"left",124:"right",115:"home",119:"end"]
                if let action = navigation[event.keyCode] { self.handler?(action);return nil }
                if event.keyCode == 36 || event.keyCode == 76 { self.handler?("enter");return nil }
                if event.keyCode == 49 { self.handler?("space");return nil }
                if let c = event.charactersIgnoringModifiers?.lowercased(),c.count == 1,let ch = c.first,self.letters.contains(ch),!event.modifierFlags.contains(.option) { self.handler?(String(ch));return nil }
                if let text = event.characters,text.allSatisfy({ "0123456789+-*/=xX:×÷−".contains($0) }) { self.handler?(text);return nil };return event
            }
        }
        deinit { if let monitor { NSEvent.removeMonitor(monitor) } }
    }
}
