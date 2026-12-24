class ExternalRenderer:
    pass


class BrowserRenderer(ExternalRenderer):
    def render(self, fig_dict):
        print("plotly: opens a browser itself")
