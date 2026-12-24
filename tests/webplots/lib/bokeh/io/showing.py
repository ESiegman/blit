def show(obj, browser=None, new="tab", notebook_handle=False, notebook_url=""):
    print("bokeh: opens a browser itself")


class _State:
    file = None


def curstate():
    return _State


def save(obj, state=None):
    pass
