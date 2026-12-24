"""Exercise the running local retrieval service without a cloud model or user data."""
import json
import time
from pathlib import Path
from urllib.request import Request, urlopen
from urllib.error import HTTPError

def search(query):
    req = Request("http://127.0.0.1:18763/search",
                  json.dumps({"query": query}).encode(),
                  {"Content-Type": "application/json"})
    with urlopen(req, timeout=5) as r:
        return json.load(r)

if __name__ == "__main__":
    cases = [("候补怎么转正", "候补规则"), ("怎么取消助搬", "退出助搬"),
                            ("推车怎样取车", "用车窗口"), ("如何改期", "修改预约"),
                            ("如何复制取还码", "取还流程"), ("助搬怎么填手机号", "加入助搬"),
                            ("桃桃怎么配置模型 ID", "隐私"), ("晚上几点停止用车", "时间和路线"),
             ("怎么报修车辆", "故障和维修"), ("怎样查看全部预约", "历史预约"),
             ("接力交接需要什么条件", "原地交接"), ("未读通知在哪里看", "通知中心"),
             ("我该怎么确认补位", "确认补位"), ("帮别人搬东西加几分", "信用与工单"),
             ("取消预约会释放车位吗", "我的预约"), ("哪里可以看成员留言", "消息")]
    rows = []
    for query, expected in cases:
        start = time.perf_counter()
        result = search(query)
        titles = [hit[0] for hit in result["hits"]]
        rank = titles.index(expected)+1 if expected in titles else 0
        rows.append(dict(query=query, expected=expected, titles=titles, rank=rank,
                         source=result["source"], version=result["version"],
                         ms=round(1000*(time.perf_counter()-start), 1)))
        assert len(titles) <= 3 and [t["title"] for t in result["trace"]] == titles
        assert all(t["score"] >= .54 for t in result["trace"])
        if query == "晚上几点停止用车":
            assert any("22:00" in hit[1] for hit in result["hits"])
        cached = search(query)
        assert cached["trace"] == result["trace"]
        assert cached["source"] == "cache" and cached["hits"] == result["hits"]
    try:
        search(" ")
    except HTTPError as e:
        assert e.code == 400
    else:
        raise AssertionError("blank query accepted")
    ranks = [r["rank"] for r in rows]
    summary = dict(samples=len(rows), top1=ranks.count(1), top3=sum(bool(i) for i in ranks),
                   mrr=round(sum(1/i for i in ranks if i)/len(rows), 4),
                   cache_first=sum(r["source"]=="cache" for r in rows))
    out = Path("build/retrieval-report.json")
    out.parent.mkdir(exist_ok=True)
    out.write_text(json.dumps(dict(summary=summary, cases=rows), ensure_ascii=False, indent=2), encoding="utf8")
    print(summary)
    for row in rows:
        if row["rank"] != 1:
            print(row["query"], row["expected"], row["titles"])
    if ranks != [1]*len(cases):
        raise SystemExit("Retrieval regression: inspect build/retrieval-report.json")
