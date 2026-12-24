class Figure:
    def __init__(self, data=None, layout=None):
        self.data, self.layout = data or [], layout or {}

    def to_dict(self):
        return {"data": self.data, "layout": self.layout}

    def show(self):
        import plotly.io
        plotly.io.show(self)

    def _ipython_display_(self):
        self.show()
