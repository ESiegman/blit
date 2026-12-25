// The Python that writes values as tables and lists variables (src/editor/
// pyvalue.hpp), run by the machine's Python: each kind of value, how many
// rows are written, what is no table, names whose values fail when they are
// looked at, and a file that is there whole or not at all. NumPy's arrays
// and pandas' frames where that Python has them.
#include <cstdio>
#include <string>

#include "process.hpp"
#include "pyvalue.hpp"

using namespace blit;

// (A line "FAIL: ..." for each that is not as it should be, then "done".)
static const char kChecks[] = R"PY(
import io, os, stat, sys, tempfile

def check(what, got, want):
    if got != want:
        print('FAIL: %s\n    expected %r\n    got      %r' % (what, want, got))

def table(x, most=1000000):
    f = io.StringIO()
    said = _blit_table(x, f, most)
    return f.getvalue().replace('\n', '|'), said

def value(expr, **ns):
    return _blit_value(expr, ns, io.StringIO())

check('a list of dicts', table([{'a': 1, 'b': 2.5}, {'a': 3, 'c': 'x'}]), ('a,b,c|1,2.5,|3,,x|', (2, 3, False)))
check('a list of lists', table([[1, 2], (3,)]), ('0,1|1,2|3,|', (2, 2, False)))
check('a list of values', table(['a,b', None]), ('index,value|0,"a,b"|1,|', (2, 2, False)))
check('an empty list', table([]), ('index,value|', (0, 2, False)))
check('a dict of columns, one shorter', table({'a': [1, 2, 3], 'b': ('x', 'y'), 'c': range(3)}), ('a,b,c|1,x,0|2,y,1|3,,2|', (3, 3, False)))
check('a dict of values', table({'lr': 0.1, 'name': 'adam', 'at': [1, 2]}), ('key,value|lr,0.1|name,adam|at,"[1, 2]"|', (3, 2, False)))
check('as many rows as are written', table([1, 2, 3], 3), ('index,value|0,1|1,2|2,3|', (3, 2, False)))
check('one more', table([1, 2, 3, 4], 3), ('index,value|0,1|1,2|2,3|', (3, 2, True)))
check('columns cut', table({'a': [1, 2, 3], 'b': [4]}, 2), ('a,b|1,4|2,|', (2, 2, True)))
check('cells with new lines and commas are counted as they are', value('x', x={'a,b': ['1\n2', '3']}), {'ok': True, 'rows': 2, 'cols': 1, 'cut': False})
no = ' (a DataFrame, an array, a dict or a list is)'
check('a string', value('x', x='hi'), {'ok': False, 'error': 'not a table: builtins.str' + no})
check('a class', value('dict'), {'ok': False, 'error': 'not a table: builtins.type' + no})
check('no such name', value('y'), {'ok': False, 'error': "NameError: name 'y' is not defined"})

class Tensor:  # (as torch has them: on a GPU until it is asked for)
    __module__ = 'torch'
    def __init__(self, a): self.a = a
    def detach(self): return self
    def cpu(self): return self
    def numpy(self): return self.a
check('a tensor', table(Tensor([[1, 2]])), ('0,1|1,2|', (1, 2, False)))

class Polars:
    __module__ = 'polars.dataframe.frame'
    columns, rows = ['n', 'w'], [(1, 'a'), (2, None), (3, 'c')]
    def head(self, n):
        p = Polars()
        p.rows = self.rows[:n]
        return p
    def iter_rows(self): return iter(self.rows)
check('a frame of polars', table(Polars(), 2), ('n,w|1,a|2,|', (2, 2, True)))

class Broken:
    shape = property(lambda s: 1 / 0)
    def __len__(self): raise RuntimeError('gone')
    def __repr__(self): raise RuntimeError('gone')
class Lengthy:
    shape = property(lambda s: 1 / 0)
    def __len__(self): return 7
    def __repr__(self): return 'lengthy\n  one'
class Panics:
    def __repr__(self): raise SystemExit(3)
class Unsaid:  # (a shape that is not a tuple)
    shape = [None, 3]
    def __repr__(self): return 'unsaid'
def variables(ns):
    f = io.StringIO()
    n = _blit_vars(ns, f)
    return n, f.getvalue().replace('\n', '|')
check('variables', variables({'b': 1, 'A': 'hi', '_c': 2, 'os': os, 'f': check, 'T': Broken, 'In': [], 'xs': list(range(9)), 'd': {'k': 1}}),
      (4, "name,type,shape,value|A,str,,'hi'|b,int,,1|d,dict,1,{'k': 1}|xs,list,9,\"[0, 1, 2, 3, 4, ...]\"|"))
got = variables({'broken': Broken(), 'lengthy': Lengthy(), 'panics': Panics(), 'unsaid': Unsaid(), 'z': 0})
check('those that fail when they are looked at', (got[0], got[1].split('|')[1].startswith('broken,Broken,,<Broken instance at'), got[1].split('|')[2:]),
      (5, True, ['lengthy,Lengthy,7,lengthy one', 'panics,Panics,,(SystemExit)', 'unsaid,Unsaid,None x 3,unsaid', 'z,int,,0', '']))
class Shell:
    user_ns_hidden = {'ours': 1}
check("IPython's own names", variables({'ours': 1, 'mine': 2, 'get_ipython': lambda: Shell}), (1, 'name,type,shape,value|mine,int,,2|'))

folder = tempfile.mkdtemp()
path = os.path.join(folder, 'v.csv')
check('a file', (_blit_file(path, _blit_table, ['\u00e9', '\ud800']), open(path, 'rb').read(), stat.S_IMODE(os.stat(path).st_mode), os.listdir(folder)),
      ((2, 2, False), b'index,value\n0,\xc3\xa9\n1,\\ud800\n', 0o600, ['v.csv']))
os.remove(path)
try:
    _blit_file(path, _blit_table, 5)
except TypeError:
    pass
check('none of what is no table', os.listdir(folder), [])

try:
    import numpy as np
except ImportError:
    np = None
if np:
    check('an array', table(np.array([1.5, 2])), ('index,value|0,1.5|1,2.0|', (2, 2, False)))
    check('of two dimensions', table(np.arange(6).reshape(2, 3), 1), ('index,0,1,2|0,0,1,2|', (1, 4, True)))
    check('of records', table(np.array([(1, 2.5)], dtype=[('n', 'i4'), ('w', 'f8')])), ('index,n,w|0,1,2.5|', (1, 3, False)))
    check('of times', table(np.array(['2027-01-02T03:04'], 'M8[ns]')), ('index,value|0,2027-01-02T03:04:00.000000000|', (1, 2, False)))
    check('of three', value('x', x=np.zeros((2, 2, 2))), {'ok': False, 'error': 'not a table: an array of 3 dimensions (2, 2, 2), and a table takes one or two'})
    check('a number', value('x', x=np.float64(3))['error'][:28], 'not a table: numpy.float64 (')
    check('a dict of arrays', table({'x': np.arange(2), 'y': np.arange(2) * 2}), ('x,y|0,0|1,2|', (2, 2, False)))
    check("arrays' variables", variables({'a': np.arange(3), 'big': np.zeros((1, 1000)), 'n': np.float64(1.5), 'o': np.array([Broken()], dtype=object)}),
          (4, 'name,type,shape,value|a,ndarray,3,int64 [0 1 2]|big,ndarray,1 x 1000,float64 [[0. 0. 0. ... 0. 0. 0.]]|n,float64,,1.5|o,ndarray,1,object|'))
try:
    import pandas as pd
except ImportError:
    pd = None
if pd:
    df = pd.DataFrame({'a': [1, 2, 3], 'b': ['x', None, 'z']})
    check('a frame', table(df), ('a,b|1,x|2,|3,z|', (3, 2, False)))
    check('cut', table(df, 2), ('a,b|1,x|2,|', (2, 2, True)))
    check('its index where it says something', table(df.set_index('a')), ('a,b|1,x|2,|3,z|', (3, 2, False)))
    check('one with no name', table(df[df.a > 1]), ('index,a,b|1,2,|2,3,z|', (2, 3, False)))
    check('a series', table(pd.Series([1, 2], name='s')), ('s|1|2|', (2, 1, False)))
    two = df.assign(c=1).set_index(['a', 'b'])
    check('an index of two', table(two.rename_axis([None, 'b'])), ('level_0,b,c|1,x,1|2,,1|3,z,1|', (3, 3, False)))
    check("a frame's variables", variables({'df': df, 's': df.a}), (2, 'name,type,shape,value|df,DataFrame,3 x 2,"a, b"|s,Series,3,int64|'))
print('done')
)PY";

int main() {
    ProcessSpec spec;
    spec.argv = {"python3", "-I", "-"};
    spec.in = spec.out = spec.err = Stdio::kPipe;
    std::string out, err;
    process_run(spec, &out, 60000, {}, std::string(kPyValues) + kChecks, &err);
    if (out == "done\n" && err.empty()) return std::printf("Python's values: ok\n"), 0;
    std::printf("%s%s\n", out.c_str(), err.c_str());
    return 1;
}
