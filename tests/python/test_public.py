import json

import httpx
import pytest

from bflib import public
from bflib.common import BfError


@pytest.fixture
def site(tmp_path):
    out = tmp_path / "site"
    (out / "assets").mkdir(parents=True)
    (out / "assets/index-a.js").write_text("console.log(1)")
    (out / "icon.svg").write_text("<svg/>")
    (out / "index.html").write_text("<h1>BookForge</h1>")
    public.write_manifest(out, "1.0.0", "a" * 40, "b" * 64)
    return out


@pytest.mark.parametrize("text, what", [("/home/" + "someone/x", "a home directory"), ("mail me at some.one" + "@example.org", "an e-mail address"), ("gh" + "p_" + "a" * 36, "a key"), ("http://192." + "168.1.4/", "a private network")])
def test_private_content_is_found(site, text, what):
    assert public.private_content(site) == []
    (site / "evidence.json").write_text(json.dumps({"x": text}))
    assert [x.split(": ")[1] for x in public.private_content(site)] == [what]


def test_only_the_loader_constant_is_exempt_from_the_home_directory_rule(site):
    (site / "a.mjs").write_text('HOME:"/home/web_user"')
    assert public.private_content(site) == []
    (site / "a.mjs").write_text('"/home/web_user2/x"')
    assert len(public.private_content(site)) == 1


def test_sources_are_not_publishable(site):
    (site / "book.hpp").write_text("struct Book;")
    assert public.private_content(site) == ["book.hpp: a source or data file"]


def test_a_release_can_be_rolled_back_and_keeps_open_pages_working(site, tmp_path, monkeypatch):
    monkeypatch.setattr(public, "ARTIFACTS", tmp_path)
    monkeypatch.setattr(public, "_identity", lambda: ["-c", "user.name=Test", "-c", "user.email=test@users.noreply.github.com"])
    remote = tmp_path / "remote.git"
    public.run(["git", "init", "-q", "--bare", "--initial-branch=main", remote])
    public.push_release(site, str(remote), "first")
    (site / "assets/index-a.js").rename(site / "assets/index-b.js")
    public.write_manifest(site, "1.1.0", "c" * 40, "d" * 64)
    public.push_release(site, str(remote), "second")
    listed = lambda: public.run(["git", "-C", remote, "ls-tree", "-r", "--name-only", "main"], capture=True).stdout.split()
    assert {"assets/index-a.js", "assets/index-b.js"} <= set(listed())
    assert public.push_rollback(str(remote)) == "1.0.0"
    assert "assets/index-b.js" not in listed()


def test_a_foreign_repository_is_never_overwritten(monkeypatch):
    class Reply:
        def __init__(self, code, out):
            self.returncode, self.stdout, self.stderr = code, out, ""
    monkeypatch.setattr(public, "run", lambda argv, **_: Reply(1, "404") if "contents" in argv[2] else Reply(0, json.dumps({"size": 12, "private": False})))
    with pytest.raises(BfError, match="was not made by this tool"):
        public._repository()


def test_the_public_check_refuses_another_release(tmp_path, monkeypatch, site):
    monkeypatch.setattr(public, "ROOT", tmp_path)
    (tmp_path / "evidence/P17").mkdir(parents=True)
    (tmp_path / "evidence/P17/publish.json").write_text(json.dumps({"version": "2.0.0", "site_sha256": "e" * 64}))
    client = httpx.Client
    answer = httpx.MockTransport(lambda _: httpx.Response(200, content=(site / "release.json").read_bytes()))
    monkeypatch.setattr(public.httpx, "Client", lambda **k: client(transport=answer, **k))
    with pytest.raises(BfError, match="published was 2.0.0"):
        public.check("https://example.org/x/")
    with pytest.raises(BfError, match="https"):
        public.check("http://127.0.0.1:8734/")
