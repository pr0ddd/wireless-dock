"""Export just the build inputs, including the three pinned Git forks and C submodules."""
import pathlib as p
import subprocess as sp
import tarfile
import os
os.chdir(p.Path(__file__).resolve().parents[1])
p.Path('dist').mkdir(exist_ok=True)
with tarfile.open('dist/WirelessDock-source.tar.gz','w:gz') as archive:
    for root in ('.','sunshine','moonlight-qt','moonlight-common-c','moonlight-common-c/enet','moonlight-common-c/nanors'):
        names=sp.check_output(['git','ls-files','--cached','--others','--exclude-standard','-z','--','.'],cwd=root)
        for fname in names.decode().split('\0'):
            path=p.Path(root)/fname
            if not path.is_file() or path.is_symlink(): continue
            if root == '.' and fname == 'PROGRESS.md': continue
            if path.suffix.lower() in ('.p8', '.p12', '.pfx'): continue
            if root=='sunshine' and not (fname.startswith('src/') or fname in ('LICENSE','NOTICE')): continue
            if root=='moonlight-qt' and not (fname.startswith('app/dock/') or fname.startswith('app/streaming/video/ffmpeg_videosamples.') or fname=='LICENSE'): continue
            if root=='.' and path.parts[0] not in ('shared','mac-host','windows-client','scripts','tests','CMakeLists.txt','docs','benchmarks','forks','LICENSE') and path.suffix!='.md': continue
            archive.add(path,arcname=path.as_posix(),recursive=False)
