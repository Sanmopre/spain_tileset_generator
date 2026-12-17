"""spain-fetch: download and align the Spanish sources for one AOI into a workspace (the fetch_core CLI with the
Spanish provider)."""
from __future__ import annotations

from fetch_core.cli import make_app

from .provider import PROVIDER

app = make_app(PROVIDER)


def main():
    app()


if __name__ == "__main__":
    main()
