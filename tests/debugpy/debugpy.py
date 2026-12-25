"""A stand-in for debugpy: what blit's kernel helper uses of it (configure,
listen, trace_this_thread) over the Debug Adapter Protocol, with Python's own
sys.settrace, so that the driven tests need no debugpy. It debugs the main
thread alone: breakpoints (with a condition), steps, an exception about to
leave the program's own code (userUnhandled), the stack, locals and globals,
evaluate. BLIT_FAKE_DEBUGPY names a file its requests are written to."""

import dis
import json
import os
import socket
import sys
import threading
import time

breaks, filters, held = {}, set(), {}
server, main = None, threading.main_thread().ident
# (`go` is a plain value, looked at now and then: Ctrl+C in the middle of a
# threading.Event's wait can leave its lock taken, and the next set() waits forever.)
state = {"mode": "run", "frame": None, "on": False, "go": False}
out, seq, objects = None, 0, []


def configure(**_):
    pass


def tell(m):
    global seq
    seq += 1
    body = json.dumps(dict(m, seq=seq)).encode()
    try:
        out.sendall(b"Content-Length: %d\r\n\r\n" % len(body) + body)
    except (OSError, AttributeError):
        pass


def event(name, **body):
    tell({"type": "event", "event": name, "body": body})


def own(frame):
    return os.path.basename(os.path.dirname(frame.f_code.co_filename)).startswith("blit-cells-")


def stack():
    f, all_ = state["frame"], []
    while f:
        if own(f):
            all_.append(f)
        f = f.f_back
    return all_


def stop(frame, reason, text=""):
    state["frame"] = frame
    objects.clear()
    state["go"] = False
    event("stopped", reason=reason, threadId=1, allThreadsStopped=True, text=text, description=text)
    while not state["go"]:
        time.sleep(0.01)
    state["frame"] = None


def trace(frame, what, arg):
    if not state["on"] or not own(frame):
        return None
    if what == "exception" and "userUnhandled" in filters and not (frame.f_back and own(frame.f_back)):
        kind, error, tb = arg
        inner = tb
        while inner.tb_next and own(inner.tb_next.tb_frame):
            inner = inner.tb_next
        held.update(kind=kind.__name__, text=str(error))
        stop(inner.tb_frame, "exception", held["text"])
    elif what == "return" and state["mode"] == "out" and state["by"][1:] and frame is state["by"][0]:
        state["mode"] = "run"  # (in the line that called it)
        stop(state["by"][1], "step")
    elif what == "line":
        mode, by = state["mode"], state.get("by")
        condition = breaks.get(frame.f_code.co_filename, {}).get(frame.f_lineno)
        if condition is not None and (not condition or eval(condition, frame.f_globals, frame.f_locals)):
            state["mode"] = "run"
            stop(frame, "breakpoint")
        elif mode == "in" or (mode == "over" and frame in by):
            state["mode"] = "run"
            stop(frame, "step")
    return trace


def trace_this_thread(on):
    sys.settrace(trace if on else None)


def line_of(path, line):
    """The first line from there that has code, as debugpy moves a breakpoint."""
    with open(path) as f:
        code = [compile(f.read(), path, "exec")]
    lines = set()
    while code:
        c = code.pop()
        lines |= {n for _, n in dis.findlinestarts(c) if n}
        code += [k for k in c.co_consts if hasattr(k, "co_code")]
    return min((n for n in lines if n >= line), default=0)


def names(held_):
    return [{"name": k, "value": repr(v), "type": type(v).__name__, "variablesReference": 0, "evaluateName": k}
            for k, v in sorted(held_.items()) if not k.startswith("_") and not callable(v) and not isinstance(v, type(sys))]


def answer(op, a):
    if op == "initialize":
        return {"supportsConfigurationDoneRequest": True, "supportsConditionalBreakpoints": True, "supportsExceptionInfoRequest": True, "supportsEvaluateForHovers": True,
                "exceptionBreakpointFilters": [{"filter": "raised", "label": "Raised Exceptions", "default": False}, {"filter": "uncaught", "label": "Uncaught Exceptions", "default": True},
                                               {"filter": "userUnhandled", "label": "User Uncaught Exceptions", "default": False}]}
    if op == "setBreakpoints":
        path, got = a["source"]["path"], []
        for b in a.get("breakpoints", []):
            at = line_of(path, b["line"])
            got.append((at, b.get("condition", "")))
        breaks[path] = {n: c for n, c in got if n}
        return {"breakpoints": [{"id": hash((path, n)) & 0xFFFFFF, "verified": bool(n), "line": n, "source": {"path": path}} for n, _ in got]}
    if op == "setExceptionBreakpoints":
        filters.clear()
        filters.update(a.get("filters", []))
    if op == "threads":
        return {"threads": [{"id": 1, "name": "MainThread"}]}
    if op == "stackTrace":
        f = [{"id": k + 1, "name": f.f_code.co_name, "line": f.f_lineno, "column": 1, "source": {"path": f.f_code.co_filename}} for k, f in enumerate(stack())]
        return {"stackFrames": f, "totalFrames": len(f)}
    if op == "scopes":
        k = 2 * a["frameId"]
        return {"scopes": [{"name": "Locals", "presentationHint": "locals", "variablesReference": k, "expensive": False}, {"name": "Globals", "variablesReference": k + 1, "expensive": False}]}
    if op == "variables":
        f = stack()[a["variablesReference"] // 2 - 1]
        return {"variables": names(f.f_globals if a["variablesReference"] % 2 else f.f_locals)}
    if op == "evaluate":
        f = stack()[a.get("frameId", 1) - 1]
        try:
            return {"result": repr(eval(a["expression"], f.f_globals, f.f_locals)), "variablesReference": 0}
        except SyntaxError:
            exec(a["expression"], f.f_globals, f.f_locals)
            return {"result": "", "variablesReference": 0}
    if op == "exceptionInfo":
        return {"exceptionId": held.get("kind", ""), "description": held.get("text", ""), "breakMode": "userUnhandled", "details": {"typeName": held.get("kind", ""), "message": held.get("text", "")}}
    return {"allThreadsContinued": True} if op == "continue" else {}


def session(sock):
    global out
    out, got, attach = sock, b"", None
    while True:
        b = sock.recv(1 << 16)
        if not b:
            break
        got += b
        while b"\r\n\r\n" in got:
            head, rest = got.split(b"\r\n\r\n", 1)
            n = int(head.split(b":")[1])
            if len(rest) < n:
                break
            m, got = json.loads(rest[:n]), rest[n:]
            op, a = m["command"], m.get("arguments") or {}
            if os.environ.get("BLIT_FAKE_DEBUGPY"):
                with open(os.environ["BLIT_FAKE_DEBUGPY"], "a") as f:
                    f.write(op + "\n")
            said = {"type": "response", "request_seq": m["seq"], "command": op, "success": True}
            if op == "attach":  # (answered once configured, as debugpy does)
                attach = said
                event("initialized")
                continue
            try:
                said["body"] = answer(op, a)
            except BaseException as e:
                said.update(success=False, message="%s: %s" % (type(e).__name__, e))
            tell(said)
            if op == "configurationDone":
                state["on"] = True
                tell(attach)
            elif op in ("continue", "next", "stepIn", "stepOut", "disconnect"):
                state["mode"], state["by"] = {"next": "over", "stepIn": "in", "stepOut": "out"}.get(op, "run"), stack()
                if op == "disconnect":
                    state["on"] = False
                    breaks.clear()
                state["go"] = True
                if op == "disconnect":
                    event("terminated")
                    sock.close()
                    return


def listen(at):
    global server
    server = socket.create_server(at)

    def serve():
        while True:
            sock, _ = server.accept()
            try:
                session(sock)
            except (OSError, ValueError):
                pass

    threading.Thread(target=serve, daemon=True).start()
    return server.getsockname()
