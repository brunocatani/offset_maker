"""Exercise the running editor through a real MCP client. No production writes."""
import asyncio
import json
import os
from pathlib import Path
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client

ROOT=Path(__file__).resolve().parents[1]

async def run():
    env=dict(os.environ,TEMP=str(ROOT/'local/tmp'),TMP=str(ROOT/'local/tmp'),PYTHONPYCACHEPREFIX=str(ROOT/'local/pycache'))
    params=StdioServerParameters(command='py',args=['-3.14',str(ROOT/'mcp/server.py')],env=env)
    async with stdio_client(params) as (read,write):
        async with ClientSession(read,write) as session:
            await session.initialize()
            async def call(tool,**args):
                result=await session.call_tool(tool,args)
                if result.isError:raise AssertionError(result)
                texts=[c.text for c in result.content if c.type=='text']
                return json.loads(texts[0]) if texts else result
            before=await call('get_pose');status=await call('get_status')
            assert status['item']=='001BEAEE' and status['hand']=='right'
            page=await call('list_items',offset=0,limit=2)
            assert page['total']==1039 and len(page['items'])==2
            assert 'handReview' in page['items'][0]
            group=await call('list_group_members')
            assert group['group']['representative_form_id']=='001BEAEE'
            stale=await session.call_tool('select_hand',{'hand':'left','expected_revision':status['revision']-1})
            assert stale.isError and (await call('get_status'))['hand']=='right'
            result=await call('select_hand',hand='left',expected_revision=status['revision'])
            selected=await call('get_pose');assert selected['right']==before['right']
            result=await call('set_joint_rotations',joints=[{'index':0,'scalar':1.8}],expected_revision=result['revision'])
            edited=await call('get_pose');assert edited['left']['values'][0]==1.8 or abs(edited['left']['values'][0]-1.8)<1.e-6
            assert edited['right']==before['right']
            invalid=await session.call_tool('set_joint_rotations',{'joints':[{'index':0,'scalar':2.1}],'expected_revision':result['revision']})
            assert invalid.isError
            assert (await call('get_status'))['revision']==result['revision']
            # Restore the unsaved left test through the same undo dispatcher.
            # Undo is intentionally exposed on the local command transport too.
            import sys
            sys.path.insert(0,str(ROOT/'mcp'))
            from server import command
            command('undo',expected_revision=result['revision'])
            current=await call('get_status')
            await call('select_hand',hand='right',expected_revision=current['revision'])
            restored=await call('get_pose');assert restored['right']==before['right']
            assert not restored['left']['present']
            await call('save_project',expected_revision=(await call('get_status'))['revision'])
            await call('open_item',form_id='000330F4')
            second=await call('get_status');assert second['item']=='000330F4'
            image=await session.call_tool('render_view',{'view':'palm'});assert not image.isError and any(c.type=='image' for c in image.content)
            await call('open_item',form_id='001BEAEE')
            assert (await call('get_pose'))['right']==before['right']
            image=await session.call_tool('render_view',{'view':'palm'});assert any(c.type=='image' for c in image.content)
            print('PASS: 1039-item catalog, group mapping, stale revisions, side isolation, 1.8 preservation, invalid edit atomicity, undo, second model, save/reopen, MCP images')

if __name__=='__main__':asyncio.run(run())
