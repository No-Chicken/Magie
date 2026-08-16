import argparse
import re
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("--input", required=True, type=Path)
parser.add_argument("--qualified", required=True, type=int)
parser.add_argument("--applied", required=True, type=int)
parser.add_argument("--rejected", required=True, type=int)
args = parser.parse_args()


def require(condition, reason):
    if not condition:
        raise SystemExit(reason)


PATTERNS = {
    "gesture": re.compile(
        r"^EEBADGE_NAV_GESTURE session=(\d+) gesture=(\d+) dir=(-1|1) "
        r"outcome=(submitted_ready|queued_ready|queued_deferred|"
        r"rejected_full|rejected_blocked|rejected_stale)$"
    ),
    "submit": re.compile(
        r"^EEBADGE_NAV_SUBMIT session=(\d+) gesture=(\d+) request=(\d+) "
        r"digest=([0-9a-fA-F]{8})$"
    ),
    "task": re.compile(
        r"^EEBADGE_NAV_TASK session=(\d+) request=(\d+) "
        r"digest=([0-9a-fA-F]{8}) result="
        r"(accepted|applied|rejected|degraded) reason=([a-z_]+)$"
    ),
    "projection": re.compile(
        r"^EEBADGE_NAV_PROJECTION session=(\d+) generation=(\d+) navigation_request=(\d+) "
        r"worker_request=(\d+) status=(in_flight|ready|degraded) "
        r"reason=([a-z_]+)$"
    ),
    "present": re.compile(
        r"^EEBADGE_NAV_PRESENT session=(\d+) gesture=(\d+) request=(\d+) "
        r"result=(completed|interrupted_promoted|allocation_failed|"
        r"preempted|timeout_recovered)$"
    ),
    "summary": re.compile(
        r"^EEBADGE_NAV_SUMMARY qualified=(\d+) submitted=(\d+) queued=(\d+) "
        r"rejected=(\d+) task_applied=(\d+) task_rejected=(\d+) "
        r"task_degraded=(\d+) presented=(\d+) pending=(\d+)$"
    ),
}

events = []
for line_no, raw in enumerate(args.input.read_text(encoding="utf-8").splitlines(), 1):
    marker = raw.find("EEBADGE_NAV_")
    if marker < 0:
        continue
    line = raw[marker:].strip()
    for kind, pattern in PATTERNS.items():
        match = pattern.fullmatch(line)
        if match:
            events.append((line_no, kind, match.groups()))
            break
    else:
        require(False, f"malformed navigation line {line_no}")

summaries = [event for event in events if event[1] == "summary"]
require(summaries, "missing summary")

gesture_events = [event for event in events if event[1] == "gesture"]
require(len(gesture_events) == args.qualified, "qualified gesture count")
gestures = {}
previous_gesture = None
for event in gesture_events:
    session, gesture = int(event[2][0]), int(event[2][1])
    require(session != 0 and gesture != 0, "zero gesture tuple")
    key = (session, gesture)
    require(key not in gestures, f"duplicate gesture tuple {key}")
    if previous_gesture is not None:
        require(
            ((gesture - previous_gesture) & 0xFFFFFFFF) == 1,
            "non-monotonic process gesture sequence",
        )
    previous_gesture = gesture
    gestures[key] = event

submits_by_gesture = {}
submits_by_request = {}
submit_events = [event for event in events if event[1] == "submit"]
for event in submit_events:
    session, gesture, request = map(int, event[2][:3])
    digest = event[2][3].lower()
    gesture_key = (session, gesture)
    request_key = (session, request)
    require(gesture_key not in submits_by_gesture, f"duplicate submit {gesture_key}")
    require(request_key not in submits_by_request, f"duplicate request {request_key}")
    require(gesture_key in gestures, f"orphan submit {gesture_key}")
    require(gestures[gesture_key][0] < event[0], "submit precedes gesture")
    submits_by_gesture[gesture_key] = event
    submits_by_request[request_key] = (event, digest)

accepted_gesture_keys = []
for event in gesture_events:
    session, gesture = int(event[2][0]), int(event[2][1])
    key = (session, gesture)
    outcome = event[2][3]
    if outcome.startswith("rejected_"):
        require(key not in submits_by_gesture, "rejected gesture submitted")
    else:
        require(key in submits_by_gesture, "accepted gesture missing submit")
        accepted_gesture_keys.append(key)

require(
    [(int(event[2][0]), int(event[2][1])) for event in submit_events]
    == accepted_gesture_keys,
    "global FIFO submit order",
)

task_by_request = {}
for event in [entry for entry in events if entry[1] == "task"]:
    key = (int(event[2][0]), int(event[2][1]))
    digest = event[2][2].lower()
    require(key in submits_by_request, f"orphan task {key}")
    require(submits_by_request[key][1] == digest, f"task digest mismatch {key}")
    task_by_request.setdefault(key, []).append(event)

present_by_gesture = {}
for event in [entry for entry in events if entry[1] == "present"]:
    key = (int(event[2][0]), int(event[2][1]))
    request_key = (key[0], int(event[2][2]))
    require(key in submits_by_gesture, f"orphan present {key}")
    require(request_key in submits_by_request, f"orphan present request {request_key}")
    require(submits_by_gesture[key] == submits_by_request[request_key][0],
            "present tuple mismatch")
    require(key not in present_by_gesture, f"duplicate present {key}")
    present_by_gesture[key] = event

previous_present_line = None
applied_count = task_rejected_count = degraded_count = 0
for key in accepted_gesture_keys:
    submit = submits_by_gesture[key]
    request_key = (key[0], int(submit[2][2]))
    task = task_by_request.get(request_key, [])
    results = [entry[2][3] for entry in task]
    require(results in (["accepted", "applied"], ["applied"], ["rejected"], ["degraded"]),
            f"invalid task chain {request_key}")
    require(all(submit[0] < entry[0] for entry in task), "task precedes submit")
    if previous_present_line is not None:
        require(previous_present_line < submit[0], "global FIFO overlap")
    if results[-1] == "applied":
        applied_count += 1
        require(key in present_by_gesture, "applied missing presentation")
        present = present_by_gesture[key]
        require(task[-1][0] < present[0], "presentation precedes applied")
        previous_present_line = present[0]
    else:
        require(key not in present_by_gesture, "unapplied gesture presented")
        task_rejected_count += results[-1] == "rejected"
        degraded_count += results[-1] == "degraded"
        previous_present_line = task[-1][0]

known_requests = set(submits_by_request)
for event in [entry for entry in events if entry[1] == "projection"]:
    request_key = (int(event[2][0]), int(event[2][2]))
    require(request_key in known_requests, "orphan projection")

previous_counters = None
for summary_event in summaries:
    counters = tuple(map(int, summary_event[2]))
    q, submitted, queued, rejected, applied, task_rejected, degraded, presented, pending = counters
    require(q == submitted + queued + rejected, "summary partition")
    prefix_gestures = [event for event in gesture_events if event[0] < summary_event[0]]
    prefix_outcomes = [event[2][3] for event in prefix_gestures]
    require(q == len(prefix_gestures), "summary qualified profile")
    require(submitted == prefix_outcomes.count("submitted_ready"), "summary submitted profile")
    require(queued == sum(value in ("queued_ready", "queued_deferred") for value in prefix_outcomes),
            "summary queued profile")
    require(rejected == sum(value.startswith("rejected_") for value in prefix_outcomes),
            "summary rejected profile")
    prefix_tasks = [event for event in events if event[1] == "task" and event[0] < summary_event[0]]
    prefix_presents = [event for event in events if event[1] == "present" and event[0] < summary_event[0]]
    require(applied == sum(event[2][3] == "applied" for event in prefix_tasks),
            "summary applied profile")
    require(task_rejected == sum(event[2][3] == "rejected" for event in prefix_tasks),
            "summary task rejected profile")
    require(degraded == sum(event[2][3] == "degraded" for event in prefix_tasks),
            "summary degraded profile")
    require(presented == len(prefix_presents), "summary presented profile")
    require(pending == q - rejected - presented - task_rejected - degraded,
            "summary pending profile")
    if previous_counters is not None:
        require(all(current >= previous for current, previous in zip(counters[:8], previous_counters[:8])),
                "summary counter regression")
    previous_counters = counters

final = tuple(map(int, summaries[-1][2]))
q, submitted, queued, rejected, applied, task_rejected, degraded, presented, pending = final
require(q == args.qualified, "final qualified")
require(applied == presented == args.applied == applied_count, "final applied/presented")
require(rejected == args.rejected, "final rejected")
require(task_rejected == task_rejected_count and degraded == degraded_count and pending == 0,
        "nonterminal final summary")
