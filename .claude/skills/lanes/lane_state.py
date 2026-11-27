"""Used by watch.py (lanes skill, "Attention highlights") to notice when the user has answered."""
import json


def is_answer(record, tool_results=False):
    """A user record that carries the user's words, not only tool results.

    Tool results are stored as "user" records too; a lane's own commands (the done
    command, for one) must not count as the user answering after a Stop. While a prompt
    waits (a permission, a question), its tool result *is* the answer: pass tool_results.
    A compaction's summary is stored as a "user" record too (isCompactSummary), and
    Claude Code also compacts idle sessions: it's never an answer.
    """
    if record.get("type") != "user" or record.get("isMeta") or record.get("isCompactSummary"):
        return False

    content = record.get("message", {}).get("content")
    if isinstance(content, str):
        return bool(content.strip())

    return any(isinstance(p, dict) and (tool_results or p.get("type") != "tool_result") for p in content or [])


def answered(transcript, offset, tool_results=False):
    """True when the transcript has an answer from the user after byte offset.

    tool_results: the lane is waiting on a prompt, whose answer is stored as a tool result."""
    try:
        with open(transcript, "rb") as f:
            f.seek(offset)
            for line in f:
                try:
                    if is_answer(json.loads(line), tool_results):
                        return True
                except ValueError:
                    pass
    except OSError:
        pass
    return False
