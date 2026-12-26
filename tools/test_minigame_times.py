"""Beste tijden van de minigames (relay.py, MinigameTimes) met een echte server en nep-spelers, zo'n 15 s : python tools/test_minigame_times.py"""
import json, os, shutil, sys, tempfile, time
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_relay as t
fouten = 0
tmp=tempfile.mkdtemp(prefix='relaytijd_'); st=os.path.join(tmp,'s.json'); f=os.path.join(tmp,'s.minigames.json')
def start():
    port=t.free_port(); r=t.start_relay(port,st,'--mates','1','--max-players','4',output=os.path.join(tmp,'uit.txt')); time.sleep(.3); return port,r
def in_(port,nick,cap=True):
    x=t.Fake(port); x.send('AUTH 0000'); x.expect('WELCOME'); x.send('CAP ROST 1'); x.send('CAP MATE 1'); x.send('CAP POPS 1')
    if cap: x.send('CAP MBEST 1')
    x.send('NICK '+nick); return x
def ok(n,c,i=''):
    global fouten
    fouten += not c
    print('ok  ' if c else 'FOUT', n, '' if c else i)
def alle(x): x.pump(.7); l=[q for q in x.lines if q.startswith('MBEST')]; x.lines[:]=[q for q in x.lines if not q.startswith('MBEST')]; return l
stop=lambda r:(r[0] if isinstance(r,tuple) else r).kill()
port,r=start()
try:
    a,b,c=in_(port,'41'),in_(port,'42'),in_(port,'43',False); time.sleep(1)
    ok('leeg begin',set(alle(a))=={'MBEST -'}); alle(b)
    a.send('MGAME surf1 5 1 1 6 9 65432'); ok('eigen tijd',alle(a)==['MBEST surf1 9 65432 9 65432 41']); ok('de ander ziet het record',alle(b)==['MBEST surf1 0 0 9 65432 41'])
    b.send('MGAME surf1 5 1 0 6 9 61000'); ok('sneller',alle(a)==['MBEST surf1 9 65432 9 61000 42']); alle(b)
    a.send('MGAME surf1 5 2 1 6 9 70000'); a.send('MGAME surf1 5 2 1 5 9 1000'); a.send('MGAME surf1 5 3 1 6 9 0'); a.send('MGAME surf1 5 3 1 6 0 50000'); ok('langzamer, bezig en tijd om tellen niet',alle(a)==[])
    a.send('MGAME bow1 6 1 1 6 40 120000'); a.send('MGAME bow1 6 2 1 6 55 120000'); ok('meer punten wint',alle(a)[-1]=='MBEST bow1 55 120000 55 120000 41')
    ok('oudere mod krijgt niets',alle(c)==[])
    with open(f) as h: ok('eigen bestand', json.load(h) == {'surf1': {'41': [9, 65432], '42': [9, 61000]}, 'bow1': {'41': [55, 120000]}})
finally: stop(r)
time.sleep(.5); port,r=start()
try:
    b=in_(port,'42'); time.sleep(.6); l=alle(b); ok('na herstart',l[-2:]==['MBEST surf1 9 61000 9 61000 42','MBEST bow1 0 0 55 120000 41'],l)
finally: stop(r)
for bad in ('{"surf1": {"41": [9, "x"], "zz": [9, 9000]}, "a b": {"41": [1, 9000]}, "surf2": 3, "surf3": {"41": [9, 9000]}}','{kapot'):
    time.sleep(.5); 
    with open(f,'w') as h: h.write(bad)
    if bad=='{kapot' and os.path.exists(f+'.bak'): os.remove(f+'.bak')
    port,r=start()
    try: b=in_(port,'42'); time.sleep(.6); l=alle(b); ok('vreemd bestand',l[-1]==('MBEST surf3 0 0 9 9000 41' if bad[1]!='k' else 'MBEST -'),l)
    finally: stop(r)
time.sleep(.5); shutil.rmtree(tmp, ignore_errors=True)
print('beste tijden :', 'alles goed' if not fouten else f'{fouten} fout')
sys.exit(fouten != 0)
