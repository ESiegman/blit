class _Inline:
    def render(self):
        return "<script type=\"text/javascript\">/* bokeh.js */" + " " * 120000 + "</script>"


INLINE = _Inline()
