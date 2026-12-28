#!/usr/bin/env python3
"""Build a patched api-impl.jar from the installed WebOS-ATL api-impl.jar (DEX) + slimvine Java classes."""
import os, re, shutil, subprocess, sys, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WORK = ROOT / 'work'
ANDROID_JAR = Path(os.environ.get('ANDROID_JAR', '/tmp/opencode/android-sdk/platforms/android-36/android.jar'))
D8 = os.environ.get('D8', '/tmp/opencode/android-sdk/build-tools/36.0.0/d8')
ORIG_JAR = Path(os.environ.get('ORIG_API_IMPL_JAR', '/tmp/opencode/atl261-manager/usr/palm/applications/io.github.sarahahzub.webosatl/rt/atl/lib/java/dex/android_translation_layer/api-impl.jar'))
OUT_JAR = ROOT / 'work' / 'api-impl-slimvine.jar'

def run(cmd, **kw):
    print('+', ' '.join(map(str, cmd)))
    subprocess.run(cmd, check=True, **kw)

def main():
    classes = WORK / 'java-classes'
    dexdir = WORK / 'slim-dex'
    smali_slim = WORK / 'slim-smali'
    smali_api = WORK / 'api-smali'
    for d in (classes, dexdir, smali_slim, smali_api):
        shutil.rmtree(d, ignore_errors=True)
    classes.mkdir(parents=True)
    dexdir.mkdir(parents=True)
    sources = sorted(str(p) for p in (ROOT / 'java' / 'src' / 'android' / 'media').glob('*.java'))
    run(['javac', '-source', '8', '-target', '8', '-Xlint:-options', '-cp', str(ANDROID_JAR), '-d', str(classes)] + sources)
    class_files = sorted(str(p) for p in classes.rglob('*.class'))
    run([D8, '--lib', str(ANDROID_JAR), '--min-api', '23', '--output', str(dexdir)] + class_files)
    run(['baksmali', 'd', str(dexdir / 'classes.dex'), '-o', str(smali_slim)])
    # original api-impl.jar -> smali tree
    orig_zip = WORK / 'api-impl-orig.zip'
    shutil.copyfile(ORIG_JAR, orig_zip)
    with zipfile.ZipFile(orig_zip) as z:
        (WORK / 'api-orig.dex').write_bytes(z.read('classes.dex'))
    run(['baksmali', 'd', str(WORK / 'api-orig.dex'), '-o', str(smali_api)])
    # overlay compiled slimvine classes into api-impl smali tree
    for src in smali_slim.rglob('*.smali'):
        rel = src.relative_to(smali_slim)
        dst = smali_api / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
    # patch MediaCodec.queueSecureInputBuffer to delegate to SlimvineMediaCodec
    mc = smali_api / 'android' / 'media' / 'MediaCodec.smali'
    text = mc.read_text()
    pat = re.compile(r'\.method public declared-synchronized queueSecureInputBuffer\(IILandroid/media/MediaCodec\$CryptoInfo;JI\)V\n.*?\.end method\n', re.S)
    new_method = '''.method public queueSecureInputBuffer(IILandroid/media/MediaCodec$CryptoInfo;JI)V
    .registers 12

    iget-object v4, p0, Landroid/media/MediaCodec;->crypto:Landroid/media/MediaCrypto;

    invoke-static/range {v4 .. v11}, Landroid/media/SlimvineMediaCodec;->queueSecureInputBuffer(Landroid/media/MediaCrypto;Landroid/media/MediaCodec;IILandroid/media/MediaCodec$CryptoInfo;JI)V

    return-void
.end method
'''
    text2, n = pat.subn(new_method, text, count=1)
    if n != 1:
        raise SystemExit('MediaCodec.queueSecureInputBuffer method not found or duplicated')
    # ATL allocates the input buffer exactly at max-input-size (34560 for 320x142 H264), which is
    # smaller than keyframes when adaptive streaming switches to 854x380; real codecs have slack.
    # Keep at least 2 MiB so Media3's disabled buffer replacement never hits it.
    old_buf = '    :cond_66\n    new-array v1, v9, [Ljava/nio/ByteBuffer;'
    new_buf = ('    :cond_66\n'
               '    const v1, 0x200000\n'
               '    if-ge v0, v1, :cond_66_slim\n'
               '    move v0, v1\n'
               '    :cond_66_slim\n'
               '    new-array v1, v9, [Ljava/nio/ByteBuffer;')
    if old_buf not in text2:
        raise SystemExit('MediaCodec.configure buffer allocation anchor not found')
    text2 = text2.replace(old_buf, new_buf, 1)
    mc.write_text(text2)
    # reassemble
    out_dex = WORK / 'api-slimvine.dex'
    run(['smali', 'a', str(smali_api), '-o', str(out_dex)])
    # package jar
    with zipfile.ZipFile(OUT_JAR, 'w', compression=zipfile.ZIP_DEFLATED) as z:
        z.writestr('META-INF/MANIFEST.MF', 'Manifest-Version: 1.0\nCreated-By: slimvine\n')
        z.write(out_dex, 'classes.dex')
    print('wrote', OUT_JAR, OUT_JAR.stat().st_size)

if __name__ == '__main__':
    main()
