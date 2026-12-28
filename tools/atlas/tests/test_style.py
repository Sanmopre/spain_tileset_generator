"""The style submodule moves to its newest version by itself, and is left alone when it has work of its own."""
import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import atlas  # noqa: E402


def git(where, *args):
    r = subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.com", "-C", str(where), *args], capture_output=True, text=True, check=True)
    return r.stdout.strip()


def commit(repo, text):
    (repo / "web").mkdir(exist_ok=True)
    (repo / "web" / "talos.css").write_text(text)
    git(repo, "add", "-A")
    git(repo, "commit", "-qm", text)


@pytest.fixture
def repos(tmp_path):
    origin, style = tmp_path / "origin", tmp_path / "style"
    origin.mkdir()
    git(origin, "init", "-q", "-b", "main")
    commit(origin, "one")
    subprocess.run(["git", "clone", "-q", str(origin), str(style)], check=True)
    git(style, "checkout", "-q", "--detach")
    return origin, style


def css(style):
    return (style / "web" / "talos.css").read_text()


def test_a_new_version_is_taken(repos):
    origin, style = repos
    assert "up to date" in atlas.update_style(style)
    commit(origin, "two")
    assert "updated" in atlas.update_style(style) and css(style) == "two"


def test_changes_and_commits_of_your_own_stay(repos):
    origin, style = repos
    commit(origin, "two")
    (style / "web" / "talos.css").write_text("mine")
    assert "local changes" in atlas.update_style(style) and css(style) == "mine"
    commit(style, "mine")
    assert "commits of its own" in atlas.update_style(style) and css(style) == "mine"


def test_without_a_network_it_stays(repos):
    origin, style = repos
    origin.rename(origin.with_name("gone"))
    assert "no newer version" in atlas.update_style(style) and css(style) == "one"
