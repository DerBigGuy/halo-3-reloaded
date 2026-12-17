"""CPU-only regression cases for the local hit registration log reader."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from hitreg import rounds, outcome

launch = "hitreg launch tick=20 weapon=88 owner=7 user=0 kind=11 shot=3 projectile=-300 zoom=0"
step = "hitreg step tick=20 projectile=-300 shot=3 type=4 target=100 node=12 biped=1"
damage = "hitreg damage tick=20 projectile=-300 shot=3 removed=0 shield=0.6,0.3 body=1,1"
end = "hitreg end tick=21 projectile=-300 shot=3 predicted=0"


def check(expected, *events):
    shots = list(rounds(events))
    assert [outcome(shot) for shot in shots] == expected
    return shots


queued = "port: hitreg fire tick=19 weapon=88 owner=7 barrel=0 create=0 predicted=0 forced=0 shot=-1"
applied = "hitreg fire tick=20 weapon=88 owner=7 barrel=0 create=1 predicted=0 forced=1 shot=3"
shot, = check(["damage observed"], queued, applied, launch, step, damage, end)
assert shot["request"] == 19 and shot["tick"] == "20"
check(["predicted only"], launch, step, end.replace("predicted=0", "predicted=1"))
check(["no vitality decrease"], launch, step, damage.replace("0.6,0.3", "0.6,0.6"), end)
check(["target removed"], launch, step, damage.replace("removed=0", "removed=1"), end)
check(["biped contact without damage record"], launch, step, damage.replace("shot=3", "shot=1"), end)
check(["other object"], launch, step.replace("biped=1", "biped=0"), end)
check(["world"], launch, step.replace("biped=1", "biped=0").replace("type=4", "type=1"), end)
check(["no contact recorded"], launch, step.replace("biped=1", "biped=0").replace("type=4", "type=0"), end)
check(["incomplete"], launch, step, damage)
check(["incomplete"], launch, step, damage.replace("body=1,1", "body=1,").replace("0.6,0.3", "0.6,0.6"), end)
check(["allocation failed"], launch.replace("projectile=-300", "projectile=-1"))
check(["incomplete", "damage observed"], launch, step, launch, step, damage, end)
check(["incomplete"], launch, step, end.replace("tick=21", "tick=1"))
print("Hit registration trace checks passed")
