import runpy, unittest, tempfile, subprocess
from pathlib import Path
policy=runpy.run_path(str(Path(__file__).with_name('switch')))

class Switch(unittest.TestCase):
    def test_i3_shell_replaces_itself(self):
        self.assertEqual(policy["LAUNCH"],"exec_always --no-startup-id exec ~/.local/bin/bar\n")

    def test_legacy_extract_keeps_nested_colors_and_excludes_bindings(self):
        sample='set $black #000000\n'+'bar {\n  colors {\n  }\n  i3bar_command i3bar -t\n}\n'*3+'bindsym Mod1+x exec no\n'
        result=policy['legacy'](sample)
        self.assertEqual(result.count('bar {'),3)
        self.assertNotIn('bindsym',result)
        self.assertNotIn('set $black',result)
        with self.assertRaises(ValueError): policy['legacy']('bar {\n}\n')

    def test_partial_or_duplicate_activation_is_rejected(self):
        tree={'nodes':[]}
        for name,(x,y,w,h) in policy['EXPECTED'].items():
            dock=dict(name='bottomdock',rect=dict(x=x,y=y,width=w,height=h),
                      nodes=[{'window_properties':{'class':'BloodBar'}}])
            tree['nodes'].append(dict(name=name,nodes=[dock]))
        self.assertTrue(policy['matches'](tree,'BloodBar'))
        tree['nodes'][0]['nodes'][0]['nodes']*=2
        self.assertFalse(policy['matches'](tree,'BloodBar'))
        self.assertFalse(policy['matches'](tree,'i3bar'))

    def test_legacy_include_inherits_workspace_colors(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            (root/'legacy').write_text('bar {\n colors {\n background $black\n }\n}\n')
            (root/'config').write_text('# i3 config file (v4)\nset $black #000000\ninclude '+str(root/'legacy')+'\n')
            subprocess.run(['i3','-C','-c',root/'config'],check=True)

if __name__=='__main__': unittest.main()
