"""Prepare catalog meshes through the existing BSA MCP server, not a new reader.

Run explicitly. Does not start the game or touch the live mod configuration.
"""
import argparse
import asyncio
import json
import os
import re
from pathlib import Path
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client

ROOT = Path(__file__).resolve().parents[1]
CATALOG = ROOT / 'data' / 'vanilla-grab-catalog' / 'catalog.json'
ARCHIVE = str(Path(os.environ['FO4VR_DATA_DIR']) / 'Fallout4 - Meshes.ba2')

async def prepare(only: str | None):
    catalog = json.loads(CATALOG.read_text(encoding='utf-8'))
    selected = {g['representative_form_id'] for g in catalog['groups'] if g['representative_form_id']}
    rows = [r for r in catalog['items'] if r['form_id'] in selected and (only is None or r['form_id'] == only)]
    if not rows: raise ValueError('No matching catalog item')
    destination = ROOT / 'local' / 'assets'
    env = dict(os.environ, TEMP=str(ROOT/'local/tmp'), TMP=str(ROOT/'local/tmp'), PYTHONPYCACHEPREFIX=str(ROOT/'local/pycache'))
    params = StdioServerParameters(command='py',args=['-3.14',str(Path(os.environ['BSA_MCP_DIR']) / 'server.py')],env=env)
    async with stdio_client(params) as (read,write):
        async with ClientSession(read,write) as session:
            await session.initialize()
            missing = [r for r in rows if not (destination / 'Meshes' / r['group_model'].replace('\\','/')).exists()]
            # The MCP server bounds a regex at 4096 characters. Group by encoded
            # size instead of assuming every model path has the same length.
            def pattern(path):
                return ''.join('['+c.lower()+c.upper()+']' if c.isalpha() else re.escape(c) for c in path)
            batches=[];batch=[];size=5
            for row in missing:
                encoded=pattern('Meshes\\'+row['group_model'])
                if batch and (size+len(encoded)+1>3500 or len(batch)==20):
                    batches.append(batch);batch=[];size=5
                batch.append((row,encoded));size+=len(encoded)+1
            if batch:batches.append(batch)
            completed=0
            for batch in batches:
                expression='(?:'+'|'.join(encoded for _,encoded in batch)+')$'
                args={'archive_path':ARCHIVE,'regex_filters':[expression],'max_entries':25}
                listed=await session.call_tool('bsa_list',args)
                data=json.loads(next(c.text for c in listed.content if c.type=='text'))
                if not data.get('ok') or data.get('entryCount') != len(batch): raise RuntimeError(f'Archive selection differs: {data}')
                result=await session.call_tool('bsa_extract',{'archive_path':ARCHIVE,'destination_path':str(destination),'regex_filters':[expression],'max_processed_files':25})
                data=json.loads(next(c.text for c in result.content if c.type=='text'))
                if not data.get('ok'): raise RuntimeError(data)
                completed+=len(batch)
                print(f'Prepared {completed}/{len(missing)} missing meshes',flush=True)
    print(f'{len(rows)} catalog representatives prepared')

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--id');args=parser.parse_args()
    asyncio.run(prepare(args.id))
