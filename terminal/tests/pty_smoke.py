import codecs, fcntl, os, pty, re, select, signal, struct, termios, time, unicodedata, tempfile
from pathlib import Path
ROOT=str(Path(__file__).resolve().parents[2])
config=tempfile.TemporaryDirectory(prefix='nerdle-pty-')
class Terminal:
    def __init__(self,w=80,h=24):
        self.w=w;self.h=h;self.x=0;self.y=0;self.grid=[[' ']*w for _ in range(h)];self.pending=''
    def feed(self,t):
        t=self.pending+t;self.pending='';i=0
        while i<len(t):
            if t[i]=='\x1b':
                if i+1>=len(t):self.pending=t[i:];break
                if t[i+1]=='[':
                    m=re.match(r'\x1b\[([0-9;?]*)([A-Za-z~])',t[i:])
                    if not m:self.pending=t[i:];break
                    a,op=m.groups();nums=[int(v) if v else 1 for v in a.lstrip('?').split(';')]
                    if op in 'Hf':self.y=nums[0]-1;self.x=(nums[1] if len(nums)>1 else 1)-1
                    elif op=='J' and nums[0]==2:self.grid=[[' ']*self.w for _ in range(self.h)]
                    i+=m.end();continue
                if t[i+1]==']':
                    end=t.find('\x07',i)
                    if end<0:self.pending=t[i:];break
                    i=end+1;continue
                i+=2;continue
            c=t[i];i+=1
            if c=='\r':self.x=0;continue
            if c=='\n':self.y=min(self.h-1,self.y+1);continue
            if ord(c)<32:continue
            w=2 if unicodedata.east_asian_width(c) in 'WF' else 1
            if 0<=self.y<self.h and 0<=self.x<self.w:
                self.grid[self.y][self.x]=c
                if w==2 and self.x+1<self.w:self.grid[self.y][self.x+1]=''
            self.x+=w
    @property
    def text(self):return '\n'.join(''.join(row) for row in self.grid)
env=dict(os.environ,XDG_CONFIG_HOME=config.name,NERDLE_DATA=ROOT+'/core/data',TERM='xterm-256color')
pid,master=pty.fork()
if pid==0:os.execve(ROOT+'/terminal/nerdle',['nerdle','--color','none','--ascii','--no-mouse'],env)
fcntl.ioctl(master,termios.TIOCSWINSZ,struct.pack('HHHH',24,80,0,0))
screen=Terminal();decoder=codecs.getincrementaldecoder('utf-8')();raw=bytearray()
def read(seconds=.15):
    until=time.monotonic()+seconds
    while time.monotonic()<until:
        ready,_,_=select.select([master],[],[],max(0,until-time.monotonic()))
        if not ready:break
        try:b=os.read(master,65536)
        except OSError:break
        if not b:break
        raw.extend(b);screen.feed(decoder.decode(b))
def send(b,seconds=.15):os.write(master,b);read(seconds)
def until(text, seconds=10):
    end=time.monotonic()+seconds
    while text not in screen.text and time.monotonic()<end:read(.1)
    assert text in screen.text,screen.text
try:
    read(1.5);assert '自定义出题' in screen.text,(len(raw),repr(bytes(raw[:500])),repr(screen.pending),screen.text)
    send(b'4');assert '输入后按 Enter' in screen.text,screen.text
    send(b'999\x15');assert '999' not in screen.text,screen.text
    send(('\x1b[200~12+35−7=41\r\n\x1b[201~').encode(),.2)
    assert '输入后按 Enter' in screen.text and '12+35-7=41' in screen.text,screen.text
    send(b'\r',.6);assert '等式不成立' in screen.text,screen.text
    send(b'\x7f0\r',.6);assert '等式校验通过' in screen.text,screen.text
    m=re.search(r'NB-[0-9A-Z]{10}',screen.text);assert m,screen.text
    code=m.group()
    send(b'\r');assert '自定义题' in screen.text and '已输入 0/10' in screen.text,screen.text
    send(b'12+35-7=40\r',1.3);assert '猜中了' in screen.text,screen.text
    send(b'\x1b');assert 'R 继续上局' in screen.text,screen.text
    send(b'5');send(code.encode()+b'\r',.3);assert '分享码' in screen.text and '已输入 0/10' in screen.text,screen.text
    send(b'\x1b');send(b'3');send(b'3',.5);assert '困难' in screen.text,screen.text
    send(b'\x1b');send(b'7');send(b'1');send(b'4',.1);until('空格')
    send(b' ',.1);until('已走 1 步',30)
    send(b'\t');assert '期望信息' in screen.text,screen.text
    send(b'\x1b');send(b'7');send(b'2');send(b'1',.1);until('第 1 步')
    send(b'\r');assert '第 2 步' in screen.text,screen.text
    send(b'g');send(b'\x1b');send(b'\x1b');send(b'7');send(b'4');assert '交换律' in screen.text,screen.text
    send(b'\x1b');send(b'7');send(b'5');assert '胜率' in screen.text,screen.text
    send(b'\x1b');send(b'7');send(b'6');send(b'\x1b[',.02);send(b'6~')
    assert '规则与帮助' in screen.text,screen.text
    send(b'\x1b');send(b'q');_,status=os.waitpid(pid,0)
    assert status==0
    assert b'38;2;' not in raw and b'48;2;' not in raw and b'38;5;' not in raw and b'48;5;' not in raw,'--color none was overwritten'
    assert b'\x1b[?1000h' not in raw,'--no-mouse was overwritten'
    print('PASS: real 80x24 PTY, custom/share/game, demo step/analysis, assist colors, settings, stats, help scroll, CLI overrides, clean exit')
finally:
    os.close(master);config.cleanup()
    try:os.kill(pid,signal.SIGKILL);os.waitpid(pid,0)
    except ProcessLookupError:pass
    except ChildProcessError:pass
