"""Tuner of the log on the shoulder and of the hand on it (research only).

It needs the client built with -DMDMP_RESEARCH=ON (tools\\build.bat research): that client reads dist\\client\\hooks.cfg
every time the file changes. Every slider here writes the whole file anew, so the game follows at once, on whoever
carries a log (the bot, or another player). The button "Pokaż wartości" prints the numbers to put in
client/game/avatars.h (CarryTuning); "Zapisz" keeps them in carry_values.txt next to this script.

    python tools\\carry_tuner.py [--hooks dist\\client\\hooks.cfg] [--bot-commands path\\commands.txt]

--bot-commands: the commands file of tools/bot (its "at x y z yaw" line turns the carrying bot), to use the buttons that
stand it so that you see it from the front or the side.
"""
import argparse
import tkinter as tk
from pathlib import Path
from tkinter import ttk

# name: (label, low, high, start). The same starts as CarryTuning in client/game/avatars.h.
LOG = [("up", "w górę (cm)", -40, 60, 17), ("forward", "do przodu (cm)", -60, 60, -10), ("right", "w prawo (cm)", -40, 40, 8),
       ("pitch", "pochylenie (°)", -180, 180, 0), ("yaw", "obrót (°)", -180, 180, 90), ("roll", "przechył (°)", -180, 180, 0),
       ("scale", "skala (%)", 10, 100, 38)]
GRIP = [("up", "dłoń: w górę (cm)", -40, 60, 4), ("forward", "dłoń: do przodu (cm)", -60, 80, 40),
        ("right", "dłoń: w prawo (cm)", -40, 40, 8)]
POLE = [("x", "łokieć: w lewo", -100, 100, -80), ("y", "łokieć: do przodu", -100, 100, -20), ("z", "łokieć: w górę", -100, 100, -50)]
FINGER = [("up", "palce: w górę", -100, 100, -37), ("forward", "palce: do przodu", -100, 100, 93),
          ("right", "palce: w prawo", -100, 100, 0)]
HAND = [("roll", "dłoń: obrót wokół długości (°)", -180, 180, 90)]
SECTIONS = [("Kłoda", "log", LOG), ("Ręka na kłodzie", "grip", GRIP), ("Łokieć", "pole", POLE), ("Palce", "finger", FINGER),
            ("Obrót dłoni", "hand", HAND)]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--hooks", default=str(Path(__file__).resolve().parent.parent / "dist" / "client" / "hooks.cfg"))
    parser.add_argument("--bot-commands", default="")
    args = parser.parse_args()
    hooks = Path(args.hooks)

    root = tk.Tk()
    root.title("Kłoda na barku: strojenie")
    root.attributes("-topmost", True)
    values = {}
    labels = {}

    def orders():
        v = {key: int(var.get()) for key, var in values.items()}
        lines = ["do carry.log 0 " + " ".join(str(v["log." + n]) for n, *_ in LOG),
                 "do carry.grip " + " ".join(str(v["grip." + n]) for n, *_ in GRIP),
                 "do carry.pole " + " ".join(str(v["pole." + n]) for n, *_ in POLE),
                 "do carry.finger " + " ".join(str(v["finger." + n]) for n, *_ in FINGER) if any(
                     v["finger." + n] for n, *_ in FINGER) else "do carry.finger 0 0 0",
                 "do carry.roll " + str(v["hand.roll"])]
        return lines, v

    pending = {"job": None}

    def write():
        pending["job"] = None
        lines, _ = orders()
        extra = teleport.get().strip()
        hooks.parent.mkdir(parents=True, exist_ok=True)
        hooks.write_text(("\n".join(([f"do player.teleport {extra}"] if extra else []) + lines)) + "\n", encoding="utf-8")
        status.set("zapisano " + hooks.name)

    def changed(*_):
        for key, var in values.items():
            labels[key].config(text=str(int(var.get())))
        if pending["job"]:
            root.after_cancel(pending["job"])
        pending["job"] = root.after(150, write)  # one write after the slider stops, not one per pixel

    frame = ttk.Frame(root, padding=8)
    frame.pack(fill="both", expand=True)
    row = 0
    for title, group, items in SECTIONS:
        ttk.Label(frame, text=title, font=("Segoe UI", 10, "bold")).grid(row=row, column=0, columnspan=3, sticky="w", pady=(8, 0))
        row += 1
        for name, label, low, high, start in items:
            key = f"{group}.{name}"
            values[key] = tk.DoubleVar(value=start)
            ttk.Label(frame, text=label, width=30).grid(row=row, column=0, sticky="w")
            ttk.Scale(frame, from_=low, to=high, variable=values[key], command=changed, length=320).grid(row=row, column=1)
            labels[key] = ttk.Label(frame, text=str(start), width=5)
            labels[key].grid(row=row, column=2)
            row += 1

    ttk.Label(frame, text="Kamera (teleport gracza: x y z kąt, puste = bez)", font=("Segoe UI", 10, "bold")).grid(
        row=row, column=0, columnspan=3, sticky="w", pady=(8, 0))
    row += 1
    teleport = tk.StringVar(value="")
    entry = ttk.Entry(frame, textvariable=teleport, width=40)
    entry.grid(row=row, column=0, columnspan=2, sticky="we")
    ttk.Button(frame, text="Wyślij", command=write).grid(row=row, column=2)
    row += 1

    def bot_turn(yaw):
        if not args.bot_commands:
            status.set("brak --bot-commands: obróć bota sam")
            return
        with open(args.bot_commands, "a", encoding="utf-8") as out:
            out.write(f"at 39419 12047 6796 {yaw}\n")
        status.set(f"bot obrócony: {yaw}°")

    buttons = ttk.Frame(frame)
    buttons.grid(row=row, column=0, columnspan=3, pady=6)
    for text, yaw in (("Bot: przodem do +x", 0), ("Bot: bokiem 90°", 90), ("Bot: bokiem -90°", -90), ("Bot: tyłem 180°", 180)):
        ttk.Button(buttons, text=text, command=lambda y=yaw: bot_turn(y)).pack(side="left", padx=2)
    row += 1

    def report():
        _, v = orders()
        log = [v["log." + n] for n, *_ in LOG]
        text = (f"LogPlace logs[kMaxCarried] = {{{{{log[0]}, {log[1]}, {log[2]}, {log[3]}, {log[4]}, {log[5]}, {log[6] / 100:.2f}f}}}};\n"
                f"float grip[3] = {{{v['grip.up']}, {v['grip.forward']}, {v['grip.right']}}};\n"
                f"float pole[3] = {{{v['pole.x'] / 100:.2f}f, {v['pole.y'] / 100:.2f}f, {v['pole.z'] / 100:.2f}f}};\n"
                f"float finger[3] = {{{v['finger.up'] / 100:.2f}f, {v['finger.forward'] / 100:.2f}f, {v['finger.right'] / 100:.2f}f}};\n"
                f"float roll = {v['hand.roll']};\n")
        print(text)
        return text

    def save():
        text = report()
        (Path(__file__).resolve().parent / "carry_values.txt").write_text(text, encoding="utf-8")
        status.set("zapisano carry_values.txt")

    actions = ttk.Frame(frame)
    actions.grid(row=row, column=0, columnspan=3)
    ttk.Button(actions, text="Pokaż wartości", command=report).pack(side="left", padx=4)
    ttk.Button(actions, text="Zapisz", command=save).pack(side="left", padx=4)
    row += 1
    status = tk.StringVar(value="")
    ttk.Label(frame, textvariable=status).grid(row=row, column=0, columnspan=3, sticky="w")
    write()
    root.mainloop()


if __name__ == "__main__":
    main()
