"""3DS games show only on a handheld that has the 3DS engine (emulators.tanuki_engine): the OS image carries it since
0.9.1, and a development build on the data partition goes first. An image built with own_os_build.py --no-3ds has
none, and then neither the launcher nor the card shows a 3DS folder whose games could not start."""
import os, re, subprocess, sys, tempfile, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ROOTFS = ROOT / 'os/buildroot/rootfs'
sys.path.insert(0, str(ROOT / 'runtime'))
import emulators

ENGINES = [str(engine) for engine in emulators.TANUKI_ENGINES]


class TanukiGateTest(unittest.TestCase):
    def gate(self, script):
        lines = [line for line in (ROOTFS / script).read_text().splitlines() if all(e in line for e in ENGINES)]
        self.assertEqual(len(lines), 1, script)
        return lines[0]

    def run_gate(self, line, tmp, present, show):
        # each engine folder moved under tmp, so the test can say which of them has a run.sh
        for n, engine in enumerate(ENGINES):
            line = line.replace(engine, f'{tmp}/e{n}')
            if n in present:
                Path(tmp, f'e{n}').mkdir(exist_ok=True)
                Path(tmp, f'e{n}/run.sh').write_text('')
        return subprocess.run(['sh', '-c', line + '\n' + show], capture_output=True, text=True).stdout

    def test_the_launcher_gets_the_3ds_folder_where_either_engine_is(self):
        session = (ROOTFS / 'usr/libexec/rgds/session').read_text()
        launch = session[session.index('$PIN $APP/bin/rgds-launcher'):]
        self.assertNotIn('3ds=', launch[:launch.index('>> $LOG')])
        self.assertIn(' $CTR ', launch)
        line = self.gate('usr/libexec/rgds/session')
        show = 'for a in $CTR; do printf "[%s]" "$a"; done'
        for present, expected in (((), ''), ((0,), 'yes'), ((1,), 'yes'), ((0, 1), 'yes')):
            with tempfile.TemporaryDirectory() as tmp:
                out = self.run_gate(line, tmp, present, show)
                self.assertEqual(out, '[--system-dir][3ds=/data/roms/3ds]' if expected else '', present)

    def test_the_3ds_folder_is_made_where_either_engine_is(self):
        rcs = (ROOTFS / 'etc/init.d/rcS').read_text()
        made = re.search(r'mkdir -p /data/rgds/userdata[^\n]*(?:\\\n[^\n]*)*', rcs).group(0)
        self.assertNotIn('/data/roms/3ds', made)
        line = self.gate('etc/init.d/rcS')
        for present in ((), (0,), (1,)):
            with tempfile.TemporaryDirectory() as tmp:
                out = self.run_gate(
                    line.replace('/data/roms/3ds', f'{tmp}/roms3ds'), tmp, present, f'[ -d {tmp}/roms3ds ] && echo made'
                )
                self.assertEqual(out.strip(), 'made' if present else '', present)

    def test_the_data_partition_engine_goes_before_the_image_one(self):
        with tempfile.TemporaryDirectory() as tmp:
            dev, image = Path(tmp, 'data'), Path(tmp, 'image')
            self.assertIsNone(emulators.tanuki_engine((dev, image)))
            image.mkdir()
            (image / 'run.sh').write_text('')
            self.assertEqual(emulators.tanuki_engine((dev, image)), image)
            dev.mkdir()
            self.assertEqual(emulators.tanuki_engine((dev, image)), image)  # an empty folder is no engine
            (dev / 'run.sh').write_text('')
            self.assertEqual(emulators.tanuki_engine((dev, image)), dev)

    def test_the_image_package_installs_the_staged_engine(self):
        mk = (ROOT / 'os/buildroot/package/rgds-core/rgds-core.mk').read_text()
        self.assertIn('cp -a $(@D)/engines $(TARGET_DIR)/usr/share/rgds/engines', mk)
        self.assertIn("stage_dir / 'engines/tanuki3ds'", (ROOT / 'tools/own_os_build.py').read_text())
        self.assertEqual(ENGINES[1], '/usr/share/rgds/engines/tanuki3ds')

    def test_the_image_build_stages_exactly_the_recorded_engine_or_stops(self):
        sys.path.insert(0, str(ROOT / 'tools'))
        import hashlib, json, own_os_build
        with tempfile.TemporaryDirectory() as tmp:
            source, stage = Path(tmp, 'engine'), Path(tmp, 'stage')
            real = own_os_build.TANUKI
            own_os_build.TANUKI = source
            try:
                with self.assertRaisesRegex(SystemExit, 'No 3DS engine staged'):
                    own_os_build.stage_tanuki(stage, False)
                own_os_build.stage_tanuki(stage, True)  # --no-3ds: nothing, on purpose
                self.assertFalse((stage / 'engines').exists())
                wrapper = (ROOT / 'tools/tanuki3ds/run.sh').read_bytes()
                flags = re.findall(rb'\b(SPIKE_[A-Z_]+)=1\b', wrapper)
                for name in (
                    b'SPIKE_PANEL_EXCHANGE', b'SPIKE_STENCIL_ONLY', b'SPIKE_SAMPLE_COLOR', b'SPIKE_SIMPLE_STATE'
                ):
                    self.assertIn(name, flags)
                files = {'run.sh': wrapper, 'ctremu': b'elf', 'lib2/libEGL_mesa.so.0': b'egl'}
                for name, body in files.items():
                    (source / name).parent.mkdir(parents=True, exist_ok=True)
                    (source / name).write_bytes(body)
                (source / 'ctremu.pt27').write_bytes(b'test build')  # not listed, not shipped
                record = {n: hashlib.sha256(b).hexdigest() for n, b in files.items()}
                (source / 'engine.json').write_text(json.dumps({'files': record}))
                # A stale bundle can be internally consistent, including its hashes.
                old = b'exec ctremu'
                (source / 'run.sh').write_bytes(old)
                stale = {**record, 'run.sh': hashlib.sha256(old).hexdigest()}
                (source / 'engine.json').write_text(json.dumps({'files': stale}))
                with self.assertRaisesRegex(SystemExit, 'Stale Tanuki3DS launcher'):
                    own_os_build.stage_tanuki(stage, False)
                (source / 'run.sh').write_bytes(wrapper)
                (source / 'engine.json').write_text(json.dumps({'files': record}))
                with self.assertRaisesRegex(SystemExit, 'lacks SPIKE_'):
                    own_os_build.stage_tanuki(stage, False)
                engine = b'\0'.join(flags) + b'\0'
                (source / 'ctremu').write_bytes(engine)
                record['ctremu'] = hashlib.sha256(engine).hexdigest()
                (source / 'engine.json').write_text(json.dumps({'files': record}))
                # an engine from before updates, mods and cheats
                with self.assertRaisesRegex(SystemExit, 'lacks content, cheats, auto-scale, wireless-any, cheats.db'):
                    own_os_build.stage_tanuki(stage, False)
                own_os_build.stage_tanuki(Path(tmp, 'plain'), False, plain=True)
                self.assertTrue((Path(tmp, 'plain/engines/tanuki3ds/ctremu')).is_file())
                files |= {
                    'features': b'content 1\ncheats 1\nauto-scale 1\nwireless-any 1\n',
                    'cheats.db': b'RGC1',
                    'cheats.LICENSE': b'GPL'
                }
                for name in ('features', 'cheats.db', 'cheats.LICENSE'):
                    (source / name).write_bytes(files[name])
                    record[name] = hashlib.sha256(files[name]).hexdigest()
                (source / 'engine.json').write_text(json.dumps({'files': record}))
                own_os_build.stage_tanuki(stage, False)
                shipped = sorted(
                    p.relative_to(stage / 'engines/tanuki3ds').as_posix() for p in stage.rglob('*') if p.is_file()
                )
                self.assertEqual(shipped, sorted([*files, 'engine.json']))
                self.assertTrue(os.access(stage / 'engines/tanuki3ds/ctremu', os.X_OK))
                (source / 'ctremu').write_bytes(b'another build')
                with self.assertRaisesRegex(SystemExit, 'does not match'):
                    own_os_build.stage_tanuki(Path(tmp, 'stage2'), False)
            finally:
                own_os_build.TANUKI = real

    def test_the_engine_build_applies_every_patch_and_removes_them_in_reverse(self):
        script = (ROOT / 'tools/tanuki3ds/build-tanuki.sh').read_text()
        applied, removed = [
            re.findall(r'\$PATCH_DIR/(rgds-[a-z0-9]+)\.patch', line) for line in script.splitlines()
            if 'git apply' in line and 'rgds-2x.patch' in line
        ]
        self.assertEqual(removed, applied[::-1])
        self.assertEqual(
            applied[applied.index('rgds-cro') + 1:], [
                'rgds-content', 'rgds-cheats', 'rgds-friends', 'rgds-bridge', 'rgds-autoscale', 'rgds-restart',
                'rgds-fill', 'rgds-keep', 'rgds-keyboard', 'rgds-rows', 'rgds-vectors', 'rgds-exclusive'
            ]
        )
        there = {patch.stem for patch in (ROOT / 'tools/tanuki3ds').glob('rgds-*.patch')}
        self.assertFalse(there - set(applied), 'a patch the build does not apply')

    def test_the_bundle_says_what_its_engine_can_do(self):
        script = (ROOT / 'tools/tanuki3ds/bundle-tanuki.sh').read_text()
        loop = script[script.index('for f in content:'):]
        loop = loop[:loop.index('"$B/features"') + len('"$B/features"')]
        plain = b'\x7fELF\0RGDS_3DS_SCALE\0'
        for engine, expected in (
            (plain, ''),
            (plain + b'RGDS_CTR_CONTENT\0RGDS_CHEAT_DIR\0', 'content 1\ncheats 1\n'),
            (
                plain + b'RGDS_CTR_CONTENT\0RGDS_CHEAT_DIR\0RGDS_3DS_AUTO\0RGDS_PLAYER_NAME\0',
                'content 1\ncheats 1\nauto-scale 1\nwireless-any 1\n'
            ),
        ):
            with tempfile.TemporaryDirectory() as tmp:
                Path(tmp, 'ctremu').write_bytes(engine)
                subprocess.run(['sh', '-ec', loop], env={**os.environ, 'B': tmp}, check=True)
                self.assertEqual(Path(tmp, 'features').read_text(), expected)

    def test_staging_takes_the_features_and_the_cheat_list_when_they_are_there(self):
        import contextlib, importlib.util, io, json
        from unittest import mock
        spec = importlib.util.spec_from_file_location('tanuki_stage', ROOT / 'tools/tanuki3ds/stage_engine.py')
        stage = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(stage)
        engine = {'run.sh': b'', 'ctremu': b'elf', 'ctremu.ini': b'', 'ctremu.pt27': b'test build', 'lib2/libx.so': b''}
        extra = {'features': b'content 1\ncheats 1\n', 'cheats.db': b'RGC1', 'cheats.LICENSE': b'GPL'}

        def staged(files):
            with tempfile.TemporaryDirectory() as tmp:
                source, target = Path(tmp, 'source'), Path(tmp, 'build/engines/tanuki3ds')
                Path(tmp, 'build').mkdir()
                for name, body in files.items():
                    (source / name).parent.mkdir(parents=True, exist_ok=True)
                    (source / name).write_bytes(body)
                out = io.StringIO()
                with mock.patch.multiple(stage, ROOT=Path(tmp), TARGET=target), contextlib.redirect_stdout(out):
                    with mock.patch('sys.argv', ['stage_engine.py', '--from', str(source)]):
                        stage.main()
                names = sorted(p.relative_to(target).as_posix() for p in target.rglob('*') if p.is_file())
                self.assertEqual(
                    sorted([*json.loads((target / 'engine.json').read_text())['files'], 'engine.json']), names
                )
                return names, out.getvalue()

        base = ['ctremu', 'ctremu.ini', 'engine.json', 'lib2/libx.so', 'run.sh']
        names, said = staged(engine)
        self.assertEqual(names, base)
        self.assertIn('features: none, plain games only', said)
        names, said = staged({**engine, **extra})
        self.assertEqual(names, sorted([*base, *extra]))
        self.assertIn('features: content, cheats\n', said)
        with self.assertRaisesRegex(SystemExit, 'ships with its licence'):
            staged({**engine, 'cheats.db': b'RGC1'})

    def test_every_language_names_the_preparing_card_and_the_engine_gets_it(self):
        from hud_theme import hud_words
        key = 'Preparing graphics\u2026'
        for catalog in sorted((ROOT / 'assets/locales').glob('*-*.tsv')):
            lines = [l for l in catalog.read_text(encoding='utf-8').splitlines() if l.startswith(key + '\t')]
            self.assertEqual(len(lines), 1, catalog.name)
            self.assertTrue(lines[0].split('\t')[1].strip(), catalog.name)
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, 'preferences.ini').write_text('language=de-DE\n')
            self.assertEqual(hud_words(ROOT, tmp)['RGDS_HUD_PREPARING'], 'Grafik wird vorbereitet\u2026')
            self.assertEqual(hud_words(ROOT, tmp)['RGDS_HUD_FAST'], 'Schnell')  # the older words keep their names


if __name__ == '__main__':
    unittest.main()
