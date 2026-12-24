"""MkDocs hook: footer year range "2024-<current year>" (the copyright text in mkdocs.yml says 2024; evaluated at every build)."""
import datetime


def on_config(config, **kwargs):
    year = datetime.date.today().year
    if year > 2024 and config.get("copyright"):
        config["copyright"] = config["copyright"].replace("&copy; 2024", "&copy; 2024\u2013%d" % year, 1)
    return config
