"""A client of `blit --sim-dap`, as the Debug tab is one."""
import json
import os
import select
import subprocess
import time


class Dap:
    def __init__(self, blit, cwd, env=None, errors=None):
        self.p = subprocess.Popen([blit, "--sim-dap"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errors, cwd=cwd, env=env)
        self.buf, self.seq, self.events, self.said = b"", 0, [], ""
        self.thread, self.why, self.at, self.frames = 1, "", "", []  # (the last stop's)

    def message(self, until):
        while True:
            head = self.buf.find(b"\r\n\r\n")
            if head >= 0:
                n = int(self.buf[:head].split(b":")[1])
                if len(self.buf) >= head + 4 + n:
                    m = json.loads(self.buf[head + 4:head + 4 + n])
                    self.buf = self.buf[head + 4 + n:]
                    if m["type"] == "event" and m["event"] == "output":
                        self.said += m["body"]["output"]
                    return m
            left = until - time.monotonic()
            if left <= 0 or not select.select([self.p.stdout], [], [], left)[0]:
                raise TimeoutError("nothing from the adapter; it said:\n" + self.said[-3000:])
            got = os.read(self.p.stdout.fileno(), 65536)
            if not got:
                raise EOFError("the adapter ended; it said:\n" + self.said[-3000:])
            self.buf += got

    def ask(self, command, seconds=60, **arguments):
        self.seq += 1
        body = json.dumps({"seq": self.seq, "type": "request", "command": command, "arguments": arguments}).encode()
        self.p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        self.p.stdin.flush()
        until = time.monotonic() + seconds
        while True:
            m = self.message(until)
            if m["type"] == "response" and m["request_seq"] == self.seq:
                return m
            self.events.append(m)

    def body(self, command, **arguments):
        m = self.ask(command, **arguments)
        if not m["success"]:
            raise RuntimeError("%s: %s" % (command, m.get("message")))
        return m.get("body", {})

    def event(self, *names, seconds=120):
        """The next event of one of these names, those before it passed over."""
        until = time.monotonic() + seconds
        while True:
            m = self.events.pop(0) if self.events else self.message(until)
            if m["type"] == "event" and m["event"] in names:
                return m["event"], m["body"]

    # What a debugger's user does.
    def breaks(self, path, *lines):
        """Each a line, or a line with its condition, hitCondition or logMessage."""
        asked = [dict(line=b) if isinstance(b, int) else b for b in lines]
        return self.body("setBreakpoints", source=dict(path=path), breakpoints=asked)["breakpoints"]

    def go(self, command="continue"):
        """On, to the next stop: where it is, or None at the simulation's end."""
        self.body(command, threadId=1)
        return self.stop()

    def stop(self):
        name, b = self.event("stopped", "terminated")
        if name == "terminated":
            return None
        self.thread, self.why = b["threadId"], b["reason"]
        self.at = b["description"].split(" at ")[-1]
        self.frames = self.body("stackTrace", threadId=self.thread)["stackFrames"]
        f = self.frames[0]
        return "%s:%d" % (os.path.basename(f["source"]["path"]), f["line"])

    def scopes(self, frame=0):
        return {s["name"]: s["variablesReference"] for s in self.body("scopes", frameId=self.frames[frame]["id"])["scopes"]}

    def variables(self, reference, **more):
        return {v["name"]: v for v in self.body("variables", variablesReference=reference, **more)["variables"]}

    def shown(self, scope, frame=0):
        return {n: v["value"] for n, v in self.variables(self.scopes(frame)[scope]).items()}

    def value(self, expression, frame=0):
        m = self.ask("evaluate", expression=expression, frameId=self.frames[frame]["id"])
        return m["body"]["result"] if m["success"] else "no: " + m["message"]

    def close(self):
        if self.p.stdin.closed:
            return
        try:
            self.ask("disconnect", seconds=20)
        except (EOFError, TimeoutError, BrokenPipeError):
            pass
        self.p.kill()
        self.p.wait()
        self.p.stdin.close()
        self.p.stdout.close()
