import gzip, hashlib, os, pathlib, sys
for root in map(pathlib.Path,sys.argv[1:]):
    directory=root/'stage'
    staged={p.relative_to(directory).as_posix() for p in directory.rglob('*')}
    contents=gzip.open(root/'image.cpio.gz','rb').read()
    cursor=0; count=0
    while True:
        header=contents[cursor:cursor+110]
        assert header[:6]==b'070701'
        size=int(header[54:62],16)
        namelen=int(header[94:102],16)
        name=contents[cursor+110:cursor+109+namelen].decode()
        if name=='TRAILER!!!':break
        cursor=(cursor+110+namelen+3)&~3
        data=contents[cursor:cursor+size]
        cursor=(cursor+size+3)&~3
        if name=='.':continue
        name=pathlib.Path(name).as_posix()
        path=directory/name
        assert name in staged and ((path.is_symlink() and os.readlink(path)==data.decode()) or
               (not path.is_symlink() and (path.is_dir() and size==0 or path.is_file() and path.read_bytes()==data))),path
        staged.remove(name)
        count+=1
    assert not staged,staged
    print(root.name,count,'complete ephemeral stage in',hashlib.sha256((root/'image.cpio.gz').read_bytes()).hexdigest(),'image.cpio.gz')
