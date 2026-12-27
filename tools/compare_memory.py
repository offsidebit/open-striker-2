#!/usr/bin/env python3
"""Play the same sessions with two builds and compare all of game memory at every frame.

    tools/compare_memory.py <old vs2> <new vs2> <cdi>

For changes that must not change behaviour, such as moving data into structures. Six sessions are random input; three
are scripted and open the menu screens random input does not reach (options, sound options, saves, name entry).
Saves to start from are taken from work/out/xdg, if there are any.
"""
import os
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def random_input(seed, frames, **extra):
    return (f"seed {seed}", frames, {"VS2_RANDOM_INPUT": str(seed), **extra})


# VS2_PRESS is "frame:button,..."; the buttons are the pad's bits (1 B, 2 A, 3 Start, 4 to 7 up, down, left, right).
SESSIONS = [
    random_input(77, 12001),
    random_input(12, 20001),
    random_input(51, 40001),
    random_input(13, 40001, VS2_CHEAT_WIN="1"),
    random_input(17, 40001, VS2_CHEAT_WIN="1"),
    random_input(303, 40001, VS2_CHEAT_WIN="1"),
    ("menus", 30800, {
        "VS2_PRESS":
            "1500:3,2100:3,2520:4,2580:2,2840:2,3050:7,3110:7,3170:5,3230:7,3290:5,3350:7,3410:5,3470:7,3530:5,"
            "3590:2,3800:5,3860:2,4120:4,4180:2,4240:7,4300:5,4360:7,4420:5,4480:6,4540:1,4720:5,4780:2,5040:5,"
            "5100:2,5360:7,5420:6,5480:5,5540:6,5600:7,5660:5,5720:6,5780:5,5840:6,5900:5,5960:7,6020:2,6080:5,"
            "6140:7,6200:2,6260:5,6320:7,6380:2,6440:5,6500:2,6710:5,6770:2,7130:2,7390:5,7450:2,7710:1,7870:1,"
            "8030:1,8290:1,8650:1,8910:4,8970:2,9230:2,9490:2,9750:1,9910:1,10070:4,10130:4,10190:2,10370:5,"
            "10430:2,10690:2,10950:2,11210:2,11470:2,11730:2,11990:2,12250:2,12510:2,12870:3,13030:5,13090:2,"
            "13250:6,13310:2,13870:3,14330:5,14390:2,14650:2,14910:2,15170:2,15430:2,15690:2,15950:2,16210:2,"
            "16670:2,19430:2,19790:3,19950:5,20010:2,20170:6,20230:2",
        "VS2_PRESS_P2": "4300:4,4360:2,4440:7,4500:5,4560:6,4620:1,4720:5,4780:2 VS2_CHEAT_WIN=2"}),
    ("arcade-banned-name", 27000, {
        "VS2_PRESS":
            "1500:3,2100:3,2520:2,2720:2,2920:2,3120:2,3320:2,3520:2,3720:2,3920:2,4120:2,4320:2,4520:2,4720:2,"
            "4920:2,5120:2,5320:2,5520:2,5720:2,5920:2,6120:2,6320:2,6520:2,6720:2,6920:2,7120:2,7320:2,7520:2,"
            "7720:2,7920:2,8120:2,8320:2,8520:2,8720:2,8920:2,9120:2,9320:2,9520:2,9720:2,9920:2,10120:2,"
            "10320:2,10520:2,10720:2,10920:2,11120:2,11320:2,11520:2,11720:2,11920:2,12120:2,12320:2,12520:2,"
            "12720:2,12920:2,13120:2,13320:2,13520:2,13720:2,13920:2,14120:2,14320:2,14520:2,14720:2,14920:2,"
            "15120:2,15320:2,15520:2,15720:2,15920:2,16120:2,16320:2,16520:2,16720:2,16920:2,17120:2,17320:2,"
            "17520:2,17720:2,17920:2,18120:2,18320:2,18520:2,18720:2,18920:2,19120:2,19320:2,19520:2,19720:2,"
            "19920:2,20120:2,20320:2,20520:2,20720:2,20920:2,21120:2,21320:2,21520:2,21720:2,21920:2,22120:2,"
            "22320:2,22520:2,22720:2,22920:2,24000:4,24060:7,24120:7,24180:7,24240:2,24300:2,24360:2,24420:2",
        "VS2_CHEAT_WIN": "1"}),
    ("arcade-empty-name", 27000, {
        "VS2_PRESS":
            "1500:3,2100:3,2520:2,2720:2,2920:2,3120:2,3320:2,3520:2,3720:2,3920:2,4120:2,4320:2,4520:2,4720:2,"
            "4920:2,5120:2,5320:2,5520:2,5720:2,5920:2,6120:2,6320:2,6520:2,6720:2,6920:2,7120:2,7320:2,7520:2,"
            "7720:2,7920:2,8120:2,8320:2,8520:2,8720:2,8920:2,9120:2,9320:2,9520:2,9720:2,9920:2,10120:2,"
            "10320:2,10520:2,10720:2,10920:2,11120:2,11320:2,11520:2,11720:2,11920:2,12120:2,12320:2,12520:2,"
            "12720:2,12920:2,13120:2,13320:2,13520:2,13720:2,13920:2,14120:2,14320:2,14520:2,14720:2,14920:2,"
            "15120:2,15320:2,15520:2,15720:2,15920:2,16120:2,16320:2,16520:2,16720:2,16920:2,17120:2,17320:2,"
            "17520:2,17720:2,17920:2,18120:2,18320:2,18520:2,18720:2,18920:2,19120:2,19320:2,19520:2,19720:2,"
            "19920:2,20120:2,20320:2,20520:2,20720:2,20920:2,21120:2,21320:2,21520:2,21720:2,21920:2,22120:2,"
            "22320:2,22520:2,22720:2,22920:2",
        "VS2_CHEAT_WIN": "1"}),
]


def play(binary, cdi, frames, settings):
    with tempfile.TemporaryDirectory(prefix="vs2cmp.") as data:
        saves = os.path.join(HERE, "work/out/xdg")
        if os.path.isdir(saves):
            shutil.copytree(saves, f"{data}/xdg")
        env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", XDG_DATA_HOME=f"{data}/xdg",
                   VS2_FAST="1", VS2_LOG="0", VS2_DRAW_ONLY_SHOTS="1", VS2_STATE_HASH="1",
                   VS2_QUIT_FRAME=str(frames), **settings)
        output = subprocess.run([binary, "--scale", "1", "--msaa", "1", "--widescreen", cdi], env=env, text=True,
                                errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout
    return [line for line in output.splitlines() if line.startswith("[statehash]")]


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    old, new, cdi = (os.path.abspath(a) for a in sys.argv[1:])
    different = False
    with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        jobs = [(name, pool.submit(play, old, cdi, frames, env), pool.submit(play, new, cdi, frames, env))
                for name, frames, env in SESSIONS]
        for name, first, second in jobs:
            a, b = first.result(), second.result()
            if len(a) > 1000 and a == b:
                print(f"{name}: {len(a)} frames, game memory identical", flush=True)
                continue
            different = True
            at = next((f"{x} | {y}" for x, y in zip(a, b) if x != y), "lengths differ")
            print(f"{name}: DIFFERENT ({len(a)} vs {len(b)} frames), first: {at}", flush=True)
    sys.exit(1 if different else 0)


if __name__ == "__main__":
    main()
