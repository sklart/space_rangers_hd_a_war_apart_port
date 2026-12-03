"""Local reports for real and interrupted runs."""
from html import escape
import json

from .input import publish


def report(directory, result):
    publish(directory / "result.json", json.dumps(result, ensure_ascii=False, indent=2) + "\n")
    rows = []
    for step in result.get("steps", []):
        rows.append("<tr>" + "".join(f"<td>{escape(str(step.get(key, '')))}</td>"
                                     for key in ("index", "op", "status", "elapsed_ms", "error")) + "</tr>")
    status = escape(result["status"])
    frames = "".join(f'<figure><img width="480" src="frames/{escape(name)}.png">'
                     f"<figcaption>{escape(name)}</figcaption></figure>" for name in result.get("frames", []))
    if (directory / "diffs/difference.png").is_file():
        frames += ('<figure><img width="640" src="diffs/difference.png">'
                   f'<figcaption>Различия · {result.get("changed_pixels", 0)} пикселей</figcaption></figure>')
    native = ""
    for engine in ("campaign", "matrixgame"):
        if (directory / engine / "result.json").is_file():
            native += f'<p><a href="{engine}/result.json">Результаты игрового стенда</a></p>'
    diagnostics = ""
    for key in ("presentation", "replay", "timing", "quicksave"):
        if key in result:
            diagnostics += f"<pre>{escape(json.dumps(result[key], ensure_ascii=False, indent=2))}</pre>"
    if "step_log" in result:
        diagnostics += '<p><a href="logs/steps.jsonl">Полный журнал шагов</a></p>'
    html = (
        '<!doctype html><html lang="ru"><meta charset="utf-8"><title>Rangers HostView</title>'
        '<style>body{font:16px system-ui;margin:2rem;color:#17233a}td,th{padding:.35rem;text-align:left}'
        'figure{margin-left:0}img{max-width:100%;height:auto}pre{white-space:pre-wrap}</style>'
        f'<h1>Rangers HostView — {status}</h1><p>{escape(result.get("error", ""))}</p>'
        f'<p>Последний успешный шаг — {result.get("last_successful_step", 0)}.</p>'
        f'<p>Время выполнения — {escape(str(result.get("elapsed_ms", "—")))} мс.</p>'
        '<p><a href="result.json">Результаты JSON</a> · <a href="manifest.json">Манифест</a> · '
        '<a href="logs/stdout.log">stdout</a> · <a href="logs/stderr.log">stderr</a></p>'
        '<table><tr><th>Шаг</th><th>Команда</th><th>Результат</th><th>мс</th><th>Ошибка</th>'
        f'</tr>{"".join(rows)}</table>{diagnostics}{native}{frames}</html>'
    )
    publish(directory / "report.html", html)
