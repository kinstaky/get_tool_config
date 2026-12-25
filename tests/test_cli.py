"""Offline behavioral tests. All edited configs and generated data live in temp dirs."""
import hashlib
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BUILD = Path(sys.argv.pop(1)).resolve() if len(sys.argv) > 1 else Path('build').resolve()
ROOT = Path(__file__).resolve().parents[1]


def cli(tool, *args, code=0):
    r = subprocess.run([str(BUILD / tool), *map(str, args)], capture_output=True, text=True, timeout=30)
    if r.returncode != code:
        raise AssertionError(f'{tool} {args}\nexit={r.returncode}, expected={code}\n{r.stdout}\n{r.stderr}')
    return json.loads(r.stdout) if r.stdout and '--format' in args and args[args.index('--format') + 1] == 'json' else r.stdout


class ConfigTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)
        self.file = self.dir / 'input.xcfg'
        self.file.write_text('''<Root>
          <A id="*"><B id="*"><x range="[0, 200]">0</x><y>2</y></B><B id="1"/><B id="2"><x>20</x></B></A>
          <A id="0"><B id="*"><x>100</x></B></A>
          <A id="1"><B id="0"><x>50</x></B><B id="1"/></A>
        </Root>''')

    def value(self, path, file=None):
        return cli('daq-config', 'get', file or self.file, path, '--format', 'json')['parameter']['typed_value']

    def test_inheritance_and_existence(self):
        self.assertEqual(self.value('A[0].B[1].x'), 0)  # local default has no local B[1] sibling
        self.assertEqual(self.value('A[0].B[2].x'), 20)
        self.assertEqual(self.value('A[1].B[0].y'), 2)  # nested inherited default
        self.assertEqual(self.value('A[1].B[0].x'), 50)
        self.assertEqual(self.value('A[1].B[1].y'), 2)
        cli('daq-config', 'get', self.file, 'A[8].B[1].x', code=2)
        cli('daq-config', 'get', self.file, 'A[0].B[8].x', code=2)
        self.assertEqual(self.value('A[*].B[*].x'), 0)

    def test_override_unset_and_source(self):
        dest = self.dir / 'new.xcfg'
        original = self.file.read_bytes()
        cli('daq-config', 'set', self.file, 'A[1].B[0].y', '8', '--output', dest)
        self.assertEqual(self.value('A[1].B[0].y', dest), 8)
        self.assertEqual(self.value('A[1].B[1].y', dest), 2)
        self.assertEqual(self.file.read_bytes(), original)
        info = cli('daq-config', 'explain', dest, 'A[1].B[1].y', '--format', 'json')['parameter']
        self.assertTrue(info['inherited'])
        self.assertIn('A[*].B[*].y', info['source_path'])
        cli('daq-config', 'unset', dest, 'A[1].B[0].y', '--in-place')
        self.assertEqual(self.value('A[1].B[0].y', dest), 2)
        self.assertTrue(dest.with_suffix('.xcfg.bak').is_file())

    def test_atomic_batch_and_invalid_values(self):
        patch = self.dir / 'edits.json'
        patch.write_text(json.dumps([{'path': 'A[1].B[0].y', 'value': '8'}, {'path': 'A[*].B[*].x', 'value': '201'}]))
        out = self.dir / 'bad.xcfg'
        cli('daq-config', 'apply', self.file, '--patch', patch, '--output', out, code=2)
        self.assertFalse(out.exists())
        self.assertEqual(self.value('A[1].B[0].y'), 2)
        cli('daq-config', 'set', self.file, 'A[*].B[*].x', 'nan', '--output', out, code=2)
        cli('daq-config', 'set', self.file, 'A[*].B[*].typo', '1', '--output', out, code=2)

    def test_create_instance_and_preview(self):
        out = self.dir / 'created.xcfg'
        cli('daq-config', 'set', self.file, 'A[8].B[1].x', '22', '--create-instance', '--output', out)
        self.assertEqual(self.value('A[8].B[1].x', out), 22)
        preview = cli('daq-config', 'set', self.file, '--select', r'Root\.A\[1\]\.B\[[01]\]\.y', '9', '--preview', '--format', 'json')
        self.assertEqual(len(preview['changes']), 2)
        self.assertEqual(self.value('A[1].B[0].y'), 2)

    def test_create_optional_integer_scalar(self):
        original = self.file.read_bytes()
        path = 'A[1].B[1].triggerPeriod_10ns'
        unknown = self.dir / 'unknown.xcfg'
        cli('daq-config', 'set', self.file, path, '25', '--output', unknown, code=2)
        self.assertFalse(unknown.exists())
        out = self.dir / 'period.xcfg'
        cli('daq-config', 'set', self.file, path, '25', '--create-scalar',
            '--type', 'int', '--unit', '10ns', '--output', out)
        self.assertEqual(self.file.read_bytes(), original)
        info = cli('daq-config', 'explain', out, path, '--format', 'json')['parameter']
        self.assertEqual((info['typed_value'], info['type'], info['unit']), (25, 'int', '10ns'))
        result = cli('daq-config', 'diff', self.file, out, '--format', 'json')
        self.assertEqual(result['changed_parameter_count'], 1)
        self.assertEqual(result['changes'][0]['kind'], 'added')
        self.assertEqual(result['changes'][0]['after']['value'], 25)
        self.assertEqual(result['changes'][0]['after']['type'], 'int')
        bad = self.dir / 'bad.xcfg'
        for args in ((path, '1.5', '--create-scalar', '--type', 'int'),
                     ('A[1].B[1].other', '1', '--create-scalar', '--type', 'real'),
                     ('A[1].B[1].other', '1', '--create-scalar'),
                     ('A[1].B[9].other', '1', '--create-scalar', '--type', 'int'),
                     ('A[1].B[0]', '1', '--create-scalar', '--type', 'int'),
                     ('A[1].B[0].x', '8', '--create-scalar', '--type', 'int')):
            cli('daq-config', 'set', self.file, *args, '--output', bad, code=2)
            self.assertFalse(bad.exists())
        self.assertEqual(self.file.read_bytes(), original)

    def test_types_ranges_and_xml_text(self):
        self.file.write_text('''<Root><i type="int" range="]0, 4[">2</i><h type="hex" range="[0x0, 0xff]">0x12</h>
        <b type="bool">TRUE</b><r type="real" range="[-inf, +inf]">1.5</r><s type="string">hello</s></Root>''')
        self.assertEqual(self.value('h'), 18)
        self.assertIs(self.value('b'), True)
        out = self.dir / 'special.xcfg'
        cli('daq-config', 'set', self.file, 's', 'a & <b> "yes"', '--output', out)
        self.assertEqual(self.value('s', out), 'a & <b> "yes"')
        cli('daq-config', 'set', self.file, 'i', '0', '--preview', code=2)
        cli('daq-config', 'set', self.file, 'i', '1.1', '--preview', code=2)
        cli('daq-config', 'set', self.file, 'b', 'yes', '--preview', code=2)
        empty = self.dir / 'empty.xcfg'
        cli('daq-config', 'set', self.file, 's', '', '--output', empty)
        self.assertEqual(self.value('s', empty), '')

    def test_include_bundle_cycle_and_repeated_include(self):
        sub = self.dir / 'sub'; sub.mkdir()
        include = self.dir / 'common.xcfg'
        include.write_text('<Defaults><!-- value doc --><x>4</x><y>5</y></Defaults>')
        self.file = sub / 'main.xcfg'
        self.file.write_text('<Root><A include="../common.xcfg"/><B include="../common.xcfg"/></Root>')
        self.assertEqual(self.value('A.x'), 4)
        bundle = self.dir / 'bundle'
        patch = self.dir / 'edits.json'
        patch.write_text('[{"path":"A.x","value":null},{"path":"B.y","value":"8"}]')
        cli('daq-config', 'apply', self.file, '--patch', patch, '--output-bundle', bundle)
        self.assertEqual(self.value('B.y', bundle / 'sub/main.xcfg'), 8)
        cli('daq-config', 'get', bundle / 'sub/main.xcfg', 'B.x', code=2)
        self.assertEqual(include.read_text(), '<Defaults><!-- value doc --><x>4</x><y>5</y></Defaults>')
        include.write_text('<Defaults><recursive include="sub/main.xcfg"/></Defaults>')
        cli('daq-config', 'validate', self.file, code=2)

    def test_supplied_configs_read_and_edit(self):
        for name in ('configure-pulser.xcfg', 'configure-pedestals.xcfg'):
            f = ROOT / 'tests/fixtures' / name
            before = hashlib.sha256(f.read_bytes()).hexdigest()
            cli('daq-config', 'validate', f)
            path = 'Node[CoBo].Instance[0].Module.readoutDepth'
            self.assertEqual(self.value(path, f), 512)
            dest = self.dir / name
            cli('daq-config', 'set', f, path, '256', '--output', dest)
            self.assertEqual(self.value(path, dest), 256)
            self.assertEqual(self.value('Node[CoBo].Instance[1].Module.readoutDepth', dest), 512)
            self.assertEqual(before, hashlib.sha256(f.read_bytes()).hexdigest())

    def test_rejects_invalid_structure(self):
        for xml in ('<Root><x>1</x><x>2</x></Root>', '<Root><x>hi<y/></x></Root>',
                    '<Root bogus="1"/>', '<!DOCTYPE Root [<!ENTITY x "abc">]><Root/>'):
            self.file.write_text(xml)
            cli('daq-config', 'validate', self.file, code=2)



class DiffTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name); self.left=self.dir/'before.xcfg'; self.right=self.dir/'after.xcfg'

    def write(self, before, after):
        self.left.write_text(before); self.right.write_text(after)

    def diff(self, *args):
        return cli('daq-config','diff',self.left,self.right,'--format','json',*args)

    def test_group_explicit_siblings_without_changing_default(self):
        def config(new):
            return '<Root><CoBo id="0"><AsAd id="*"><A>1</A></AsAd>'+''.join(
                f'<AsAd id="{i}"><A>{20 if new else 10+i}</A></AsAd>' for i in range(4))+'</CoBo></Root>'
        self.write(config(False),config(True))
        r=self.diff(); self.assertEqual(r['schema_version'],2)
        self.assertEqual(r['changed_parameter_count'],4);self.assertEqual(len(r['changes']),1)
        g=r['changes'][0];self.assertEqual(g['path'],'CoBo[0].AsAd[*].A')
        self.assertEqual(g['count'],4);self.assertFalse(g['before_uniform'])
        self.assertEqual(g['after']['value'],20)
        self.assertEqual([m['before']['value'] for m in g['members']],[10,11,12,13])
        self.assertEqual(r['default_changes'],[])
        self.assertEqual(len(self.diff('--expand')['changes']),4)

    def test_default_change_reports_effects_and_literal_default_separately(self):
        def config(value):
            return f'<Root><AsAd id="*"><A>{value}</A></AsAd>'+''.join(f'<AsAd id="{i}"/>' for i in range(4))+'</Root>'
        self.write(config(1),config(2));r=self.diff()
        self.assertEqual(r['changes'][0]['path'],'AsAd[*].A')
        self.assertEqual(r['changes'][0]['count'],4)
        self.assertEqual(len(r['default_changes']),1)
        self.assertTrue(r['changes'][0]['members'][0]['after_source']['inherited'])

    def test_unchanged_sibling_prevents_wildcard_summary(self):
        def config(value):
            return f'<Root><AsAd id="*"><A>{value}</A></AsAd>'+''.join(f'<AsAd id="{i}"/>' for i in range(3))+'<AsAd id="3"><A>90</A></AsAd></Root>'
        self.write(config(1),config(2));r=self.diff()
        self.assertEqual(len(r['changes']),3)
        self.assertTrue(all(not c['grouped'] for c in r['changes']))
        self.assertNotIn('AsAd[3].A',[c['path'] for c in r['changes']])

    def test_same_effect_different_representation(self):
        self.write('<Root><AsAd id="*"><A>3</A></AsAd><AsAd id="0"/><AsAd id="1"/></Root>',
                   '<Root><AsAd id="*"><A>3</A></AsAd><AsAd id="0"><A>3</A></AsAd><AsAd id="1"><A>3</A></AsAd></Root>')
        self.assertEqual(self.diff()['changes'],[])
        self.assertEqual(len(self.diff('--stored')['changes']),2)

    def test_unused_default_change_does_not_invent_instances(self):
        self.write('<Root><AsAd id="*"><A>1</A></AsAd></Root>',
                   '<Root><AsAd id="*"><A>2</A></AsAd></Root>')
        r=self.diff();self.assertTrue(r['equivalent']);self.assertEqual(r['changes'],[])
        self.assertEqual(len(r['default_changes']),1)

    def test_nested_grouping_keeps_exact_members(self):
        def config(value):
            return '<Root>'+''.join(f'<CoBo id="{c}">'+''.join(f'<AsAd id="{a}"><A>{value}</A></AsAd>' for a in range(4))+'</CoBo>' for c in range(2))+'</Root>'
        self.write(config(1),config(2));r=self.diff();g=r['changes'][0]
        self.assertEqual(g['path'],'CoBo[*].AsAd[*].A');self.assertEqual(g['count'],8)
        self.assertEqual(len(set(m['path'] for m in g['members'])),8)

    def test_different_target_values_and_added_instances(self):
        self.write('<Root><AsAd id="0"><A>1</A></AsAd><AsAd id="1"><A>1</A></AsAd></Root>',
                   '<Root><AsAd id="0"><A>2</A></AsAd><AsAd id="1"><A>3</A></AsAd><AsAd id="2"><A>2</A></AsAd></Root>')
        r=self.diff();self.assertEqual(len(r['changes']),3)
        self.assertEqual([c['kind'] for c in r['changes']],['changed','changed','added'])
        self.assertTrue(all(not c['grouped'] for c in r['changes']))

    def test_removals_and_noncontiguous_ids(self):
        self.write('<Root><AsAd id="0"><A>1</A></AsAd><AsAd id="3"><A>1</A></AsAd></Root>','<Root/>')
        g=self.diff()['changes'][0];self.assertEqual(g['path'],'AsAd[*].A')
        self.assertEqual(g['kind'],'removed');self.assertEqual(g['count'],2)
        self.assertEqual([m['path'] for m in g['members']],['AsAd[0].A','AsAd[3].A'])

    def test_scope_and_metadata(self):
        self.write('<Root><CoBo id="0"><A unit="mV">1</A></CoBo><CoBo id="1"><A>1</A></CoBo></Root>',
                   '<Root><CoBo id="0"><A unit="V">1</A></CoBo><CoBo id="1"><A>2</A></CoBo></Root>')
        self.assertEqual(len(self.diff()['changes']),1)
        self.assertEqual(self.diff('--scope','CoBo[0]')['changes'],[])
        r=self.diff('--scope','CoBo[0]','--metadata');self.assertEqual(r['changes'][0]['before']['unit'],'mV')
        self.assertEqual(r['changes'][0]['after']['unit'],'V')


    def test_root_scope_and_missing_scope(self):
        self.write('<Root><A>1</A></Root>', '<Root><A>2</A></Root>')
        self.assertEqual(self.diff('--scope','Root')['changed_parameter_count'],1)
        cli('daq-config','diff',self.left,self.right,'--scope','Missing[0]','--format','json',code=2)

    def test_include_differences_and_output_formats(self):
        a=self.dir/'a.xcfg';b=self.dir/'b.xcfg'
        a.write_text('<Default><A>1</A></Default>');b.write_text('<Default><A>2</A></Default>')
        self.write('<Root><AsAd id="0" include="a.xcfg"/><AsAd id="1" include="a.xcfg"/></Root>',
                   '<Root><AsAd id="0" include="b.xcfg"/><AsAd id="1" include="b.xcfg"/></Root>')
        r=self.diff();self.assertEqual(r['changes'][0]['count'],2)
        self.assertEqual(r['changes'][0]['members'][0]['after_source']['source_file'],str(b))
        text=cli('daq-config','diff',self.left,self.right,'--format','text')
        self.assertIn('AsAd[*].A: 1 (int) -> 2 (int) [2 path(s)]',text)
        cli('daq-config','diff',self.left,self.right,'--format','markdown',code=2)


if __name__ == '__main__':
    unittest.main()
