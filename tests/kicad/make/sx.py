# A small S-expression reader and writer for KiCad files.
import re
TOK = re.compile(r'\s*(?:(\()|(\))|"((?:[^"\\]|\\.)*)"|([^\s()"]+))')
class Q(str): pass  # a quoted string
def parse(text):
    stack=[[]]; pos=0
    while True:
        m=TOK.match(text,pos)
        if not m or m.end()==pos: break
        pos=m.end()
        if m.group(1): stack.append([])
        elif m.group(2): l=stack.pop(); stack[-1].append(l)
        elif m.group(3) is not None: stack[-1].append(Q(m.group(3).replace('\\"','"').replace('\\\\','\\')))
        else: stack[-1].append(m.group(4))
    return stack[0]
def dump(x, ind=0):
    if isinstance(x,list):
        if all(not isinstance(e,list) for e in x):
            return "("+" ".join(dump(e) for e in x)+")"
        s="("+" ".join(dump(e) for e in x if not isinstance(e,list))
        for e in x:
            if isinstance(e,list): s+="\n"+"\t"*(ind+1)+dump(e,ind+1)
        return s+"\n"+"\t"*ind+")"
    if isinstance(x,Q): return '"'+x.replace('\\','\\\\').replace('"','\\"')+'"'
    return str(x)
def find(l,key): return [e for e in l if isinstance(e,list) and e and e[0]==key]
def first(l,key):
    f=find(l,key); return f[0] if f else None
