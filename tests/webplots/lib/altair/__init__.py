"""A stand-in for Altair, as much of it as blit_web and a script use."""


class _Renderers:
    active = "default"

    def __init__(self):
        self.all = {}

    def register(self, name, fn):
        self.all[name] = fn

    def enable(self, name):
        self.active = name


renderers = _Renderers()


class TopLevelMixin:
    def show(self):
        print("altair: needs IPython")

    def _repr_mimebundle_(self, *args, **kwargs):
        return renderers.all[renderers.active](self.to_dict())


class Chart(TopLevelMixin):
    def __init__(self, data, title=""):
        self.data, self.title = data, title

    def to_dict(self, context=None):
        return {"$schema": "https://vega.github.io/schema/vega-lite/v6.4.1.json", "data": self.data, "title": self.title}
