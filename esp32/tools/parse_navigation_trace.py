import argparse, re
from pathlib import Path
parser = argparse.ArgumentParser()
parser.add_argument("--input", required=True, type=Path)
parser.add_argument("--qualified", required=True, type=int)
parser.add_argument("--applied", required=True, type=int)
parser.add_argument("--rejected", required=True, type=int)
args = parser.parse_args()
def require(condition, reason):
    if not condition: raise SystemExit(reason)
def index_unique(source, kind, key_group):
    result = {}
    for event in source:
        if event[1] != kind: continue
        key = int(event[2][key_group])
        require(key not in result, f"duplicate {kind} {key}")
        result[key] = event
    return result
def task_events_for(source, request, digest):
    return [e for e in source if e[1] == "task" and
            e[2][1] == request and e[2][2].lower() == digest]
def present_events_for(source, gesture, request):
    return [e for e in source if e[1] == "present" and
            int(e[2][1]) == gesture and e[2][2] == request]
def later_present(source, gesture):
    return any(e[1] == "present" and int(e[2][1]) == gesture for e in source)
PATTERNS = {
 "gesture": re.compile(r"^EEBADGE_NAV_GESTURE session=(\d+) gesture=(\d+) dir=(-1|1) outcome=([a-z_]+)$"),
 "submit": re.compile(r"^EEBADGE_NAV_SUBMIT session=(\d+) gesture=(\d+) request=(\d+) digest=([0-9a-fA-F]{8})$"),
 "task": re.compile(r"^EEBADGE_NAV_TASK session=(\d+) request=(\d+) digest=([0-9a-fA-F]{8}) result=(accepted|applied|rejected|degraded) reason=([a-z_]+)$"),
 "projection": re.compile(r"^EEBADGE_NAV_PROJECTION generation=(\d+) navigation_request=(\d+) worker_request=(\d+) status=(in_flight|ready|degraded) reason=([a-z_]+)$"),
 "present": re.compile(r"^EEBADGE_NAV_PRESENT session=(\d+) gesture=(\d+) request=(\d+) result=(completed|interrupted_promoted|allocation_failed|preempted|timeout_recovered)$"),
 "summary": re.compile(r"^EEBADGE_NAV_SUMMARY qualified=(\d+) submitted=(\d+) queued=(\d+) rejected=(\d+) task_applied=(\d+) task_rejected=(\d+) task_degraded=(\d+) presented=(\d+) pending=(\d+)$"),
}
events = []
for line_no, raw in enumerate(args.input.read_text(encoding="utf-8").splitlines(), 1):
    marker = raw.find("EEBADGE_NAV_")
    if marker < 0:
        continue
    line = raw[marker:].strip()
    matched = False
    for kind, pattern in PATTERNS.items():
        match = pattern.fullmatch(line.strip())
        if match:
            events.append((line_no, kind, match.groups())); matched = True; break
    require(matched, f"malformed navigation line {line_no}")
summaries = [event for event in events if event[1] == "summary"]
require(len(summaries) == 1, "exactly one summary")
gestures = index_unique(events, "gesture", key_group=1)
require(sorted(gestures) == list(range(1, args.qualified + 1)), "contiguous gestures")
submits = index_unique(events, "submit", key_group=1)
requests = index_unique(events, "submit", key_group=2)
for gesture, (_, _, fields) in gestures.items():
    outcome = fields[3]
    if outcome.startswith("rejected_"):
        require(gesture not in submits and not later_present(events, gesture), "rejected has ownership line")
    else:
        require(gesture in submits, "accepted gesture missing submit")
for gesture, submit_event in submits.items():
    submit = submit_event[2]
    request, digest = submit[2], submit[3].lower()
    task = task_events_for(events, request, digest)
    require([entry[2][3] for entry in task] == ["accepted", "applied"], "task chain")
    present = present_events_for(events, gesture, request)
    require(len(present) == 1 and submit_event[0] < task[0][0] <
            task[1][0] < present[0][0], "ordered terminal chain")
summary = tuple(map(int, summaries[0][2]))
q, submitted, queued, rejected, applied, task_rejected, degraded, presented, pending = summary
require(q == args.qualified == submitted + queued + rejected, "summary partition")
require(applied == presented == args.applied == len(submits), "applied/presented count")
require(rejected == args.rejected and task_rejected == degraded == pending == 0, "terminal summary")
