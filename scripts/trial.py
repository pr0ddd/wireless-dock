"""Ephemeral two-process hardware test. No PIN, certificates or media written to disk."""
import argparse, os, pathlib, re, select, socket, subprocess as sp, sys, time
root=pathlib.Path(__file__).resolve().parents[1]
os.chdir(root)
p=argparse.ArgumentParser()
p.add_argument('--ssh',help='OpenSSH profile for your own paired lab Windows PC')
p.add_argument('--tracks',type=int,choices=[1,2,3],default=3)
p.add_argument('--fps',type=int,choices=[60,90,120],default=90)
p.add_argument('--duration',type=int,default=5,choices=range(3,61))
p.add_argument('--preview',action='store_true')
p.add_argument('--screens',action='store_true',help='Temporary fullscreen windows on three physical monitors')
p.add_argument('--desktop',action='store_true',help='Use actual virtual desktop content instead of drawing moving test cards')
p.add_argument('--reconnect',action='store_true',help='Reconnect once with no PIN in a headless test')
p.add_argument('--borrow-center',action='store_true',help='Test only the live Wireless Dock center without creating any display or sending audio')
p.add_argument('--444',dest='yuv444',action='store_true',help='Require HEVC Main444 on center')
p.add_argument('--desk-rate',action='store_true',help='Target 75/150/75 Mbps instead of 45 Mbps per display')
p.add_argument('--hidpi',action='store_true',help='Use 2x backing and SCK downsampling for center')
p.add_argument('--portrait',action='store_true',help='1080x1920 right display with client rotation')
p.add_argument('--layout',action='store_true',help='Use app-scoped placement and temporary primary display')
p.add_argument('--native',action='store_true',help='Temporarily create virtual screens and change layout')
args=p.parse_args()
if args.borrow_center:
    if args.native or args.layout or args.hidpi or args.reconnect: p.error('borrowed center is read-only')
    args.tracks=1
    args.desktop=True
if args.tracks==1 and not (args.borrow_center or args.layout or args.native): p.error('single track requires --borrow-center or a new native display')
remote='127.0.0.1'
host=remote
ssh=[]
if args.ssh:
    if not re.fullmatch('[a-zA-Z0-9_][a-zA-Z0-9._@-]*',args.ssh): p.error('invalid profile')
    resolved=sp.check_output(['ssh','-G',args.ssh],text=True,stderr=sp.DEVNULL)
    remote=socket.gethostbyname(re.search('^hostname (.+)$',resolved,re.M).group(1))
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
        sock.connect((remote,49829))
        host=sock.getsockname()[0]
    ssh=['ssh','-T','-o','BatchMode=yes','-o','ConnectTimeout=8',args.ssh]
def line(stream,tag):
    deadline=time.monotonic()+25
    data=b""
    while len(data)<32768 and time.monotonic()<deadline:
        if not select.select([stream],[],[],1)[0]: continue
        chunk=os.read(stream.fileno(),4096)
        if not chunk: break
        data+=chunk
        result=re.search(rb"(?:^|\n)"+tag.encode()+rb" ([0-9]+)\r?\n",data)
        if result: return result[1].decode()
    raise RuntimeError('Missing '+tag+' message')
cmd=['build/dock/mac-host/WirelessDockHost.app/Contents/MacOS/WirelessDockHost','--trial',remote,str(args.tracks)]
if args.reconnect:
    if args.preview or args.screens or args.native or args.layout or args.duration>25: p.error('reconnect uses existing displays with headless output for <=25 s')
    cmd.append('--reconnect')
if args.borrow_center: cmd.append("--borrow-center")
if args.desktop: cmd.append('--desktop')
if args.layout: args.native=True; cmd.append('--layout')
if args.native: cmd.append('--native')
h=sp.Popen(cmd,stdin=sp.PIPE,stdout=sp.PIPE,text=True)
c=None
try:
    port=line(h.stdout,'PORT')
    opts=['--trial',host,port,str(args.tracks),str(args.fps),str(args.duration)]
    if args.reconnect: opts.append('--reconnect')
    if args.borrow_center: opts.append("--borrow-center")
    if args.yuv444: opts.append("--444")
    if args.desk_rate: opts.append("--desk-rate")
    if args.hidpi: opts.append("--hidpi")
    if args.portrait: opts.append('--portrait')
    if args.preview: opts.append('--preview')
    if args.screens: opts.append('--screens')
    if ssh:
        cmd=ssh+[r'cd /d C:\dev\WirelessDock && call deps\env.cmd >nul && build\windows-client\WirelessDockClient.exe '+' '.join(opts)]
        if args.screens or args.preview:
            mode='screens' if args.screens else 'preview'
            cmd=ssh+[fr'powershell.exe -NoProfile -File C:\dev\WirelessDock\src\scripts\interactive-trial.ps1 -Server {host} -Port {port} -Tracks {args.tracks} -Fps {args.fps} -Seconds {args.duration} -Mode {mode}']
            if args.portrait: cmd[-1]+=' -Portrait 1'
            if args.yuv444: cmd[-1]+=' -FullChroma 1'
            if args.desk_rate: cmd[-1]+=' -DeskRate 1'
            if args.borrow_center: cmd[-1]+=' -BorrowCenter 1'
            if args.hidpi: cmd[-1]+=' -HiDpi 1'
    else:
        cmd=['build/dock/windows-client/WirelessDockClient']+opts
    c=sp.Popen(cmd,stdout=sp.PIPE,text=True)
    secret=line(c.stdout,'PAIR')
    if len(secret)!=4: raise RuntimeError('Invalid transient PIN')
    h.stdin.write(secret+'\n')
    h.stdin.flush()
    del secret
    cr=c.wait(timeout=args.duration+48)
    hr=h.wait(timeout=12)
    print(f'{args.tracks} tracks, requested {args.fps} fps, client exit {cr}, host exit {hr}')
    sys.exit(cr or hr)
finally:
    if c and c.poll() is None: c.terminate()
    if h.poll() is None:
        h.stdin.close()
        try: h.wait(timeout=6)
        except sp.TimeoutExpired:
            if not args.native: h.terminate()
            else: print('Waiting for automatic display cleanup',file=sys.stderr); h.wait(timeout=125)
