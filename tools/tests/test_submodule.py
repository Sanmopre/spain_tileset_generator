"""A submodule goes to the version recorded in the repository, and is left alone when it has work of its own."""
import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import submodule  # noqa: E402


def git(where, *args):
    r = subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.com", "-C", str(where), *args], capture_output=True, text=True, check=True)
    return r.stdout.strip()


def commit(repo, text):
    (repo / "talos.css").write_text(text)
    git(repo, "add", "-A")
    git(repo, "commit", "-qm", text)


@pytest.fixture
def repos(tmp_path, monkeypatch):
    """The origin of the style, with versions one and two, and a project that records version one."""
    for k, v in {"GIT_CONFIG_COUNT": "1", "GIT_CONFIG_KEY_0": "protocol.file.allow", "GIT_CONFIG_VALUE_0": "always"}.items():
        monkeypatch.setenv(k, v)
    origin, project = tmp_path / "origin", tmp_path / "project"
    for p in (origin, project):
        p.mkdir()
        git(p, "init", "-q", "-b", "main")
    commit(origin, "one")
    (project / "external").mkdir()
    git(project, "submodule", "--quiet", "add", str(origin), "external/style")
    git(project, "commit", "-qm", "style one")
    commit(origin, "two")
    return origin, project / "external" / "style"


def css(style):
    return (style / "talos.css").read_text()


def test_recorded_is_the_rule(repos):
    _, style = repos
    good, said = submodule.take(style)
    assert good and "recorded version" in said and css(style) == "one"
    assert submodule.take(style, "newest") and css(style) == "two"
    good, said = submodule.take(style)
    assert good and "was" in said and css(style) == "one"


def test_a_missing_one_is_fetched(repos):
    _, style = repos
    git(style.parents[1], "submodule", "deinit", "-q", "-f", "external/style")
    assert not css_exists(style)
    assert submodule.take(style)[0] and css(style) == "one"


def css_exists(style):
    return (style / "talos.css").exists()


def test_a_recorded_version_that_is_not_here_yet_is_fetched(repos):
    origin, style = repos
    project = style.parents[1]
    git(project, "update-index", "--cacheinfo", f"160000,{git(origin, 'rev-parse', 'HEAD')},external/style")
    git(project, "commit", "-qm", "style two")      # what git pull brings: the note, not the files
    assert css(style) == "one"
    assert submodule.take(style)[0] and css(style) == "two"


def test_a_newest_version_that_does_not_fit_is_not_taken(repos):
    _, style = repos
    good, said = submodule.take(style, "newest", lambda: css(style) != "two")
    assert good and "does not fit" in said and css(style) == "one"


def test_changes_and_commits_of_your_own_stay(repos):
    _, style = repos
    (style / "talos.css").write_text("mine")
    for which in ("recorded", "newest"):
        assert "local changes" in submodule.take(style, which)[1] and css(style) == "mine"
    commit(style, "mine")
    for which in ("recorded", "newest"):
        assert "commit of your own" in submodule.take(style, which)[1] and css(style) == "mine"


def test_without_a_network(repos):
    origin, style = repos
    origin.rename(origin.with_name("gone"))
    assert submodule.take(style)[0]
    good, said = submodule.take(style, "newest")
    assert good and "no newer version" in said and css(style) == "one"


def test_a_plain_copy_is_used_as_it_is(tmp_path):
    (tmp_path / "x").mkdir()
    (tmp_path / "x" / "file").touch()
    assert submodule.take(tmp_path / "x") == (True, "a plain copy, taken as it is")
