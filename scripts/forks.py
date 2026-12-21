"""Save or restore the exact local fork commits, retaining upstream history."""
from pathlib import Path
import subprocess as sp
import os, sys

os.chdir(Path(__file__).resolve().parents[1])
forks={
    'sunshine': ('SunshineStream/Sunshine','2ad5224a79f5c89a9ca064d0c4a75efe81474338'),
    'moonlight-qt': ('moonlight-stream/moonlight-qt','55b2e2e8f5c73b51aef77300d597e205bddaceda'),
    'moonlight-common-c': ('moonlight-stream/moonlight-common-c','ab8181cabaea5deb69d4c7d3911a04ecdfa4e114'),
}
mode=sys.argv[1] if len(sys.argv)==2 else ''
if mode not in ('export','restore','verify'): sys.exit('Usage: python3 scripts/forks.py export|restore|verify')
Path('forks').mkdir(exist_ok=True)
for path,(repo,base) in forks.items():
    bundle=Path('forks',path+'.bundle').resolve()
    git=['git','-C',path]
    if mode=='restore' and not Path(path).exists():
        sp.run(['git','clone','--filter=blob:none','--origin','upstream','--no-checkout','https://github.com/'+repo+'.git',path],check=True)
        sp.run(git+['fetch',str(bundle),'refs/heads/wireless-dock:refs/heads/wireless-dock'],check=True)
        sp.run(git+['switch','wireless-dock'],check=True)
        sp.run(git+['submodule','update','--init','--recursive','--depth','1'],check=True)
    if not Path(path,'.git').exists(): sys.exit(f'{path} is not a Git fork. Use the source archive directly or restore in a fresh checkout.')
    if mode=='export':
        if sp.check_output(git+['status','--porcelain']).strip(): sys.exit(f'{path} has local changes')
        sp.run(git+['bundle','create',str(bundle),'refs/heads/wireless-dock','^'+base],check=True)
    sp.run(git+['bundle','verify',str(bundle)],check=True)
    target=sp.check_output(git+['bundle','list-heads',str(bundle)],text=True).split()[0]
    if sp.check_output(git+['rev-parse','HEAD'],text=True).strip()!=target:
        sys.exit(f'{path}: differs from exported commit {target}. Existing worktrees are never overwritten.')
    print(repo,base,'->',target)
