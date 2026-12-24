from plotly.io._base_renderers import BrowserRenderer


class Renderers(dict):
    default = "browser"


renderers = Renderers(browser=BrowserRenderer())


def show(fig):
    renderers[renderers.default].render(fig.to_dict())
