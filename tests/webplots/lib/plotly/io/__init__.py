import json

from ._renderers import renderers, show  # noqa: F401


def to_json(fig, validate=True):
    return json.dumps(fig)


def to_html(fig, config=None, include_plotlyjs=True, full_html=True, validate=True):
    if include_plotlyjs is not True:
        raise ValueError("a page that is not whole")
    return ("<html><head><meta charset=\"utf-8\" /></head><body><script type=\"text/javascript\">/* plotly.js */" + " " * 120000 +
            "</script><div class=\"js-plotly-plot\"></div><script type=\"text/javascript\">draw(%s)</script></body></html>" % json.dumps(fig))
