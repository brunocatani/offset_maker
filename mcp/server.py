"""MCP adapter for the manually launched Offset Maker desktop application."""
import argparse
import json
import os
from pathlib import Path
from mcp.server.fastmcp import FastMCP, Image

ROOT = Path(__file__).resolve().parents[1]
CATALOG_PATH = ROOT / 'data' / 'vanilla-grab-catalog' / 'catalog.json'
os.environ['TEMP'] = os.environ['TMP'] = str(ROOT / 'local' / 'tmp')
AUTHORING_RULES = json.loads((ROOT / 'mcp' / 'authoring_rules.json').read_text(encoding='utf-8'))
CATALOG = json.loads(CATALOG_PATH.read_text(encoding='utf-8'))
CATALOG_ITEMS = {item['form_id']:item for item in CATALOG['items']}
ELIGIBLE_FORM_IDS = {form_id for group in CATALOG['groups'] for form_id in group.get('eligible_member_ids', [])}
# The authorized batch is every eligible non-weapon catalog form, both hands (user, 2026-09-29).
BATCH_HANDS = ('right', 'left')
CATALOG_TARGETS = []
for group in CATALOG['groups']:
    for form_id in group.get('eligible_member_ids', []):
        item = CATALOG_ITEMS.get(form_id)
        if item and item.get('record_type') != 'WEAP' and 'gun_or_melee_separate_weapon_grip_pipeline' not in item.get('notes', []):
            CATALOG_TARGETS.append(item)
mcp = FastMCP('Offset Maker', instructions=json.dumps(AUTHORING_RULES, ensure_ascii=False, indent=2))

def command(method: str, params: dict | None = None, expected_revision: int | None = None) -> dict:
    request = {'method':method, 'params':params or {}}
    if expected_revision is not None:
        request['expectedRevision'] = expected_revision
    # Qt QLocalServer on Windows uses a local named pipe. Each call has its own
    # connection, so a dead client cannot keep a half-read document transaction.
    with open(r'\\.\pipe\OffsetMaker.local', 'r+b', buffering=0) as pipe:
        pipe.write(json.dumps(request, allow_nan=False).encode() + b'\n')
        chunks = bytearray()
        while not chunks.endswith(b'\n'):
            part = pipe.read(65536)
            if not part: raise RuntimeError('Editor disconnected before completing command')
            chunks.extend(part)
            if len(chunks) > 64*1024*1024: raise RuntimeError('Editor response too large')
    result = json.loads(chunks)
    if not result.get('ok'): raise RuntimeError(result.get('error','Editor rejected command'))
    return result

@mcp.tool()
def get_authoring_rules() -> dict:
    """Read the user's required realistic-use grip guidance before authoring or starting a batch."""
    return AUTHORING_RULES

@mcp.tool()
def get_status() -> dict:
    """Read the active object, physical hand, revision and review state."""
    return command('status')

@mcp.tool()
def list_items(offset: int = 0, limit: int = 50) -> dict:
    """Page the vanilla representative catalog; limit is at most 200."""
    return command('list_items', {'offset':offset,'limit':limit})

@mcp.tool()
def get_batch_status() -> dict:
    """Count progress per form ID and hand across the user's authorized non-weapon batch."""
    reviewed = {hand:0 for hand in BATCH_HANDS}; notes_missing={hand:0 for hand in BATCH_HANDS}
    states = {hand:{} for hand in BATCH_HANDS}
    for item in CATALOG_TARGETS:
        project = ROOT / 'workspace' / f"{item['plugin']}_{item['form_id']}.project.json"
        record = json.loads(project.read_text(encoding='utf-8')) if project.is_file() else {}
        for hand in BATCH_HANDS:
            state = record.get(hand,{}).get('review','not_started')
            states[hand][state] = states[hand].get(state,0)+1
            if state == 'offline_reviewed':
                if record.get(hand,{}).get('reviewNote','').strip(): reviewed[hand]+=1
                else: notes_missing[hand]+=1
    return {'totalForms':len(CATALOG_TARGETS),'hands':list(BATCH_HANDS),'reviewedPerHand':reviewed,'reviewNotesMissing':notes_missing,'statesPerHand':states,
            'remainingHandAuthorings':sum(len(CATALOG_TARGETS)-count for count in reviewed.values())}

@mcp.tool()
def list_batch_targets(offset: int = 0, limit: int = 50) -> dict:
    """Page individual eligible form IDs. Shared meshes never count as authored offsets."""
    start=max(0,offset); count=max(1,min(200,limit)); page=[]
    for item in CATALOG_TARGETS[start:start+count]:
        project=ROOT/'workspace'/f"{item['plugin']}_{item['form_id']}.project.json"
        saved=json.loads(project.read_text(encoding='utf-8')) if project.is_file() else {}
        row={k:item.get(k) for k in ('plugin','form_id','name','editor_id','record_type','group_id','group_model','template_form_id','object_bounds','notes','console_batch')}
        row['handReview']={hand:saved.get(hand,{}).get('review','not_started') for hand in BATCH_HANDS}
        row['reviewNotes']={hand:saved.get(hand,{}).get('reviewNote','') for hand in BATCH_HANDS}
        page.append(row)
    return {'offset':start,'returned':len(page),'total':len(CATALOG_TARGETS),'items':page}

@mcp.tool()
def open_item(form_id: str) -> dict:
    """Save pending work and open any eligible form ID, including non-representative members."""
    return command('open_item',{'id':form_id})

@mcp.tool()
def select_hand(hand: str, expected_revision: int) -> dict:
    """Choose physical left or right hand, preserving the independent other pose."""
    return command('select_hand',{'hand':hand},expected_revision)

@mcp.tool()
def get_pose() -> dict:
    """Read all exact joint rotations, placement, source baseline and profile."""
    return command('get_pose')

@mcp.tool()
def import_offset(path: str, expected_revision: int) -> dict:
    """Import a local ROCK JSON as an unapproved starting pose, never a good-fit label."""
    return command('import_offset',{'path':path},expected_revision)

@mcp.tool()
def set_object_pose(translate: list[float], rotation_xyzw: list[float], expected_revision: int) -> dict:
    """Set object placement in ROCK grab-proxy local game units; normalized quaternion."""
    return command('set_object_pose',{'translate':translate,'rotation':rotation_xyzw},expected_revision)

@mcp.tool()
def set_joint_rotations(joints: list[dict], expected_revision: int) -> dict:
    """Edit up to 15 joints: index 0-14, rotation xyzw or scalar 0-2. Thumb to little, proximal to distal."""
    return command('set_joints',{'joints':joints},expected_revision)

@mcp.tool()
def render_view(view: str = 'palm', zoom: float = 1.0) -> Image:
    """Render this exact hand-pose hash. Six review views: palm, back, both sides and two opposite obliques (iso and iso_reverse). Top/bottom remain available."""
    result = command('render',{'view':view,'zoom':zoom})
    return Image(path=result['path'])

@mcp.tool()
def set_both_hands(enabled: bool) -> dict:
    """Show the other hand holding the same object at its saved pose (view only; evaluation needs it off)."""
    return command('set_both_hands',{'enabled':enabled})

@mcp.tool()
def evaluate_pose() -> dict:
    """Measure current geometry; reports limits explicitly and never certifies runtime quality."""
    return command('evaluate')

@mcp.tool()
def save_project(expected_revision: int) -> dict:
    """Atomically save the editable project with its original baseline."""
    return command('save',expected_revision=expected_revision)

@mcp.tool()
def export_offset(expected_revision: int) -> dict:
    """Export selected hand to the local exports folder; never modifies the game directory."""
    return command('export',expected_revision=expected_revision)

@mcp.tool()
def set_review_state(state: str, expected_revision: int, note: str = '') -> dict:
    """Set candidate/needs_review, or offline_reviewed after a note and six saved view images of this exact hand pose."""
    return command('set_review_state',{'state':state,'note':note},expected_revision)

@mcp.tool()
def export_both_hands(expected_revision: int) -> dict:
    """Export both authored hands into one format-3 file while preserving unrelated source fields."""
    return command('export_both', expected_revision=expected_revision)

@mcp.tool()
def list_group_members() -> dict:
    """Inspect eligible model-sharing variants and notes before deciding equivalence."""
    return command('list_group_members')

@mcp.tool()
def expand_reviewed_group(approved_equivalent_ids: list[str], expected_revision: int) -> dict:
    """Stage a reviewed pose for explicitly inspected equivalent records. Rejects known variant-dependent items and never deploys."""
    return command('expand_group',{'approvedEquivalentIds':approved_equivalent_ids},expected_revision)

if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--command', help='Single local JSON request for diagnostics')
    args = parser.parse_args()
    if args.command:
        request = json.loads(args.command)
        print(json.dumps(command(request['method'],request.get('params'),request.get('expectedRevision'))))
    else:
        mcp.run()
