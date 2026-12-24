def file_html(obj, resources, title):
    return "<html><head><title>%s</title>%s</head><body><div data-root-id=\"p1\"></div></body></html>" % (title, resources.render())
