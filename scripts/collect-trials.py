"""Extract counters only. No addresses, certificates, PINs, audio or pixels."""
from pathlib import Path
import re,csv
root=Path(__file__).resolve().parents[1]
folder=root/'benchmarks'
folder.mkdir(exist_ok=True)
def write(name,fields,rows):
    with (folder/name).open('w',newline='') as f:
        out=csv.writer(f,lineterminator='\n')
        out.writerow(fields.split())
        out.writerows(rows)
totals=[]
buckets=[]
for test in ['two','three','win3','screens','native90','native120','placement','layout','portrait','reconnect',
             'desk-hd444','desk-one444']:
    text=(root/'build'/(test+'.log')).read_text(errors='replace')
    assert 'client exit 0, host exit 0' in text and 'verified= true' in text
    n=int(re.search(r'(\d+) tracks, requested',text)[1])
    for step,part in enumerate(text.split('Resuming with paired certificate'),1):
        channels=re.findall(r'(left|center|right) received=(\d+) decoded=(\d+) rendered=(\d+) dropped=(\d+) backend=([^ ]+).*hw=(\d+)',part)
        assert len(channels)==n
        for row in channels:
            totals.append([test,step,*row])
        k=0
        for bucket in part.split('RTT ')[:-1]:
            data=re.findall(r'FPS +capture (\d+) +encode (\d+) +receive (\d+) +render (\S+)\s+ms +capture (\S+) +encode (\S+) +decode (\S+) +render (\S+)\s+([0-9.]+) Mbps +drops (\d+) \+ (\d+) +jitter ([0-9.]+)',bucket)
            if len(data)!=n: continue
            k+=1
            rtt=part.split('RTT ')[k].split()[0]
            for i,row in enumerate(data):
                buckets.append([test,step,k,channels[i][0],*[x if re.fullmatch('[0-9.]+',x) else '' for x in row],rtt])
write('totals.csv','test connection role received decoded rendered client_drops backend hw',totals)
write('intervals.csv','test connection interval role capture_fps encode_fps rx_fps render_fps capture_ms encode_ms decode_submit_ms present_submit_ms rx_mbps host_drops client_drops jitter_ms control_rtt_ms',buckets)
