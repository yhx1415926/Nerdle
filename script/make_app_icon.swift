import AppKit
let target = CommandLine.arguments[1]
let image = NSImage(size:NSSize(width:1024,height:1024))
image.lockFocus()
func color(_ hex:UInt32) -> NSColor { NSColor(srgbRed:CGFloat((hex>>16)&255)/255,green:CGFloat((hex>>8)&255)/255,blue:CGFloat(hex&255)/255,alpha:1) }
color(0xF5F6EE).setFill();NSBezierPath(roundedRect:NSRect(x:0,y:0,width:1024,height:1024),xRadius:210,yRadius:210).fill()
let symbols = ["1","+","2","=","3","✓"]
for index in 0..<6 {
    let col=index%3,row=index/3,rect=NSRect(x:130+col*265,y:530-row*270,width:235,height:235)
    let fill:UInt32 = [0x638571,0x9B83A5,0xE1E7DD,0xE1E7DD,0x638571,0x9B83A5][index]
    color(fill).setFill();NSBezierPath(roundedRect:rect,xRadius:38,yRadius:38).fill()
    let attrs:[NSAttributedString.Key:Any] = [.font:NSFont.systemFont(ofSize:126,weight:.semibold),.foregroundColor: index==2 || index==3 ? color(0x344539):NSColor.white]
    let text=NSAttributedString(string:symbols[index],attributes:attrs),size=text.size()
    text.draw(at:NSPoint(x:rect.midX-size.width/2,y:rect.midY-size.height/2))
}
image.unlockFocus()
let cg=image.cgImage(forProposedRect:nil,context:nil,hints:nil)!
let bitmap=NSBitmapImageRep(cgImage:cg)
try bitmap.representation(using:.png,properties:[:])!.write(to:URL(fileURLWithPath:target))
