import io
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from jsondiff import Differ


def diff(before, after, ignore_added=False):
    out = io.StringIO()
    Differ(out, ignore_added=ignore_added).visit(before, after)
    return out.getvalue()


class JsonDiffTest(unittest.TestCase):
    def test_missing_member(self):
        state = {'buffer': None}
        self.assertIn('buffer: <missing> -> null', diff({}, state))
        self.assertEqual('', diff({}, state, ignore_added=True))
        self.assertIn('buffer: null -> <missing>', diff(state, {}, ignore_added=True))

    def test_missing_array_element(self):
        self.assertIn('<missing> -> null', diff([1], [1, None]))
        self.assertIn('null -> <missing>', diff([1, None], [1]))

    def test_missing_multiline_string(self):
        state = {'shader': 'a\nb\n'}
        self.assertEqual('{\n  shader: \n    + "a\\n"\n    + "b\\n"\n}\n', diff({}, state))
        self.assertEqual('{\n  shader: \n    - "a\\n"\n    - "b\\n"\n}\n', diff(state, {}))


if __name__ == '__main__':
    unittest.main()
