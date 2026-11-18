"""Run a bounded sequence of MCP requests from a local JSON file.

Useful to reproduce an authoring session or connect an agent without changing
global Codex configuration. Images and response evidence stay under the project.
"""
import argparse
import asyncio
import base64
import json
import os
from pathlib import Path
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client

ROOT=Path(__file__).resolve().parents[1]

async def run(request_file: Path, output: Path):
    requests=json.loads(request_file.read_text(encoding='utf-8-sig'))
    if not isinstance(requests,list) or not 1<=len(requests)<=200:
        raise ValueError('Expected 1-200 explicit MCP requests')
    output.mkdir(parents=True,exist_ok=True)
    env=dict(os.environ,TEMP=str(ROOT/'local/tmp'),TMP=str(ROOT/'local/tmp'),PYTHONPYCACHEPREFIX=str(ROOT/'local/pycache'))
    params=StdioServerParameters(command='py',args=['-3.14',str(ROOT/'mcp/server.py')],env=env)
    async with stdio_client(params) as (read,write):
        async with ClientSession(read,write) as session:
            await session.initialize()
            tools=await session.list_tools()
            (output/'tools.json').write_text(json.dumps([t.name for t in tools.tools],indent=2))
            for i,request in enumerate(requests):
                args=request.get('arguments',{})
                if args.get('expected_revision')=='current':
                    status=await session.call_tool('get_status',{})
                    state=json.loads(next(c.text for c in status.content if c.type=='text'))
                    args['expected_revision']=state['revision']
                result=await session.call_tool(request['tool'],args)
                if result.isError:raise RuntimeError(result)
                name=f'{i:03d}-{request["tool"]}'
                values=[]
                for content in result.content:
                    if content.type=='image':
                        (output/(name+'.png')).write_bytes(base64.b64decode(content.data))
                    elif content.type=='text':
                        try:values.append(json.loads(content.text))
                        except json.JSONDecodeError:values.append(content.text)
                (output/(name+'.json')).write_text(json.dumps(values,indent=2),encoding='utf-8')
                print(f'{name}: complete',flush=True)

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('requests',type=Path);parser.add_argument('--output',type=Path,required=True);args=parser.parse_args()
    root=ROOT.resolve();destination=args.output.resolve()
    if not destination.is_relative_to(root):raise ValueError('Evidence output must stay under Offset Maker')
    asyncio.run(run(args.requests,destination))
