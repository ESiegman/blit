from bokeh.io import show  # noqa: F401
from bokeh.model import Model


class _Title:
    def __init__(self, text):
        self.text = text


class figure(Model):
    def __init__(self, title=""):
        self.title = _Title(title)
