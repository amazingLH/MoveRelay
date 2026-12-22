"""Exercise the running local retrieval service without a cloud model or user data."""
import json
from urllib.request import Request, urlopen
from urllib.error import HTTPError

def search(query):
    req = Request("http://127.0.0.1:18763/search",
                  json.dumps({"query": query}).encode(),
                  {"Content-Type": "application/json"})
    with urlopen(req, timeout=5) as r:
        return json.load(r)

if __name__ == "__main__":
    for query, expected in [("候补怎么转正", "候补规则"), ("怎么取消助搬", "退出助搬"),
                            ("推车怎样取车", "用车窗口")]:
        result = search(query)
        assert 1 <= len(result["hits"]) <= 3 and result["hits"][0][0] == expected, result
        cached = search(query)
        assert cached["source"] == "cache" and cached["hits"] == result["hits"]
    try:
        search(" ")
    except HTTPError as e:
        assert e.code == 400
    else:
        raise AssertionError("blank query accepted")
    print("Top-1 fixtures, Redis replay and input validation OK")
