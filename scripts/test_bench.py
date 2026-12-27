import runpy, unittest
from pathlib import Path
bench = runpy.run_path(str(Path(__file__).with_name('bench')))

class Metrics(unittest.TestCase):
    def test_cpu_includes_children(self):
        fields = ['0'] * 24
        fields[13:17] = ['1','2','30','40']
        fields[1] = '(name with spaces)'
        self.assertEqual(bench['ticks'](' '.join(fields)),73)
    def test_missing_pid_invalidates_sample(self):
        with self.assertRaises(FileNotFoundError):
            bench['sample']([999999999])

if __name__ == '__main__':
    unittest.main()
