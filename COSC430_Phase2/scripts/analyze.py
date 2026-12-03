#!/usr/bin/env python3
"""Read real Phase 2 trial CSVs and generate descriptive statistics and figures.
No results are invented; files must be produced by the C benchmark executables.
"""
import csv
import math
import statistics
import sys
from collections import defaultdict
from pathlib import Path

IO_METHODS = ['read_write', 'fread_fwrite', 'mmap', 'sendfile']
PROC_METHODS = ['fork_exec', 'vfork_exec', 'posix_spawn']

def get_data(filename, expected):
    with open(filename, newline='', encoding='utf-8') as f:
        reader = csv.DictReader(f)
        if not set(expected).issubset(reader.fieldnames or []):
            raise ValueError(f'{filename}: missing expected CSV columns')
        data = list(reader)
    if not data:
        raise ValueError(f'{filename}: no data')
    return data

def summarize(rows, group_keys, metric):
    groups = defaultdict(list)
    for row in rows:
        key = tuple(row[k] for k in group_keys)
        value = float(row[metric])
        if not math.isfinite(value) or value <= 0:
            raise ValueError(f'Invalid {metric} value in {row}')
        groups[key].append(value)
    result = []
    for key, values in sorted(groups.items(), key=lambda item: (int(item[0][1]), item[0][0])):
        result.append(dict(zip(group_keys, key), count=len(values),
                           mean=statistics.mean(values), median=statistics.median(values),
                           stdev=statistics.stdev(values) if len(values) > 1 else 0.,
                           minimum=min(values), maximum=max(values)))
    return result

def save_summary(path, rows, keys):
    with open(path, 'w', newline='', encoding='utf-8') as f:
        writer = csv.DictWriter(f, fieldnames=keys+['count','mean','median','stdev','minimum','maximum'])
        writer.writeheader()
        for row in rows:
            writer.writerow({k: f'{row[k]:.6f}' if isinstance(row[k], float) else row[k] for k in writer.fieldnames})

def print_summary(name, rows, size_key, units):
    print(f'\n{name} (median {units}, across independent trials)')
    print(f'  {"Method":15s} {"Size":>7s} {"Trials":>7s} {"Median":>13s} {"Mean":>13s} {"StdDev":>13s}')
    for r in rows:
        print(f'  {r["method"]:15s} {r[size_key]:>7s} {r["count"]:7d} {r["median"]:13.3f} {r["mean"]:13.3f} {r["stdev"]:13.3f}')

def plot_results(io, process, output):
    try:
        import matplotlib
        matplotlib.use('Agg')
        import matplotlib.pyplot as plt
    except ImportError:
        print('\nMatplotlib not installed. CSV/statistics were saved, but graphs were skipped.')
        print('Install in Ubuntu: sudo apt install python3-matplotlib')
        return False
    chart_dir = output/'figures'
    chart_dir.mkdir(parents=True, exist_ok=True)
    styles=['-', '--', '-.', ':']
    grays=['0.05','0.30','0.50','0.70']
    def setup():
        fig,ax=plt.subplots(figsize=(8.2,5.0))
        ax.grid(axis='y', alpha=0.20)
        ax.spines['top'].set_visible(False)
        ax.spines['right'].set_visible(False)
        return fig,ax
    fig,ax=setup()
    for i,method in enumerate(IO_METHODS):
        vals=sorted((int(r['size_mib']),r['median']) for r in io if r['method']==method)
        if vals: ax.plot([v[0] for v in vals], [v[1] for v in vals],
                         marker='o', linestyle=styles[i], color=grays[i], linewidth=2,
                         label=method.replace('_','/'))
    ax.set_title('File copy throughput by file size')
    ax.set_xlabel('File size (MiB)')
    ax.set_ylabel('Median throughput (MiB/s)')
    ax.set_xticks([1,8,32]); ax.legend(frameon=False)
    fig.tight_layout(); fig.savefig(chart_dir/'file_io_throughput.png',dpi=180)
    fig.savefig(chart_dir/'file_io_throughput.pdf'); plt.close(fig)
    fig,ax=setup()
    for i,method in enumerate(PROC_METHODS):
        vals=sorted((int(r['parent_memory_mib']),r['median']) for r in process if r['method']==method)
        if vals: ax.plot([v[0] for v in vals], [v[1] for v in vals],
                         marker='o', linestyle=styles[i], color=grays[i], linewidth=2,
                         label=method.replace('_','+'))
    ax.set_title('Process creation cost by parent memory footprint')
    ax.set_xlabel('Additional committed parent memory (MiB)')
    ax.set_ylabel('Median time per launch + wait (microseconds)')
    ax.set_xticks([0,64,256]); ax.legend(frameon=False)
    fig.tight_layout(); fig.savefig(chart_dir/'process_creation_latency.png',dpi=180)
    fig.savefig(chart_dir/'process_creation_latency.pdf'); plt.close(fig)
    return True

def main():
    if len(sys.argv)!=4:
        raise SystemExit('Usage: python3 scripts/analyze.py IO_CSV PROCESS_CSV OUTPUT_DIRECTORY')
    io_in,proc_in,out=sys.argv[1:]
    output=Path(out); output.mkdir(parents=True,exist_ok=True)
    io_data=get_data(io_in,['method','size_mib','trial','elapsed_ms','throughput_mib_s'])
    p_data=get_data(proc_in,['method','parent_memory_mib','trial','iterations','total_ms','us_per_launch'])
    if {r['method'] for r in io_data} != set(IO_METHODS): raise ValueError('Missing a file I/O method')
    if {r['method'] for r in p_data} != set(PROC_METHODS): raise ValueError('Missing a process creation method')
    io_time=summarize(io_data,['method','size_mib'],'elapsed_ms')
    io_speed=summarize(io_data,['method','size_mib'],'throughput_mib_s')
    proc=summarize(p_data,['method','parent_memory_mib'],'us_per_launch')
    save_summary(output/'io_time_summary.csv',io_time,['method','size_mib'])
    save_summary(output/'io_throughput_summary.csv',io_speed,['method','size_mib'])
    save_summary(output/'process_summary.csv',proc,['method','parent_memory_mib'])
    print_summary('FILE I/O',io_speed,'size_mib','MiB/s')
    print_summary('PROCESS CREATION',proc,'parent_memory_mib','microseconds/launch')
    made=plot_results(io_speed,proc,output)
    print('\nFiles written: io_time_summary.csv, io_throughput_summary.csv, process_summary.csv')
    if made: print('Graphs written: figures/file_io_throughput.png and figures/process_creation_latency.png')
    print('Note: comparisons reflect cached file transfers, not durable disk writes (no fsync).')

if __name__=='__main__':
    main()
