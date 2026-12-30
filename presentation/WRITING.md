# Writing guide for modules, labs, and code

The scope of each module, its figures, and its slide count are in `README.md` (sections 3 and 4). `README.md` is owned by the editor: do not change it.

## Module file: `presentation/NN-name.md`

- Front matter keys, all required: `module`, `title`, `part`, `minutes`, `slides`, `labs` (`labNN`), `kernel: 7.4`. `slides` is the exact number of `## ` headings.
- One slide per `## ` heading. The title states the point of the slide. No `# ` heading, no `---` separators.
- One idea per slide: about 90 words, or a table of at most 8 rows, or 16 lines of code of at most 92 columns. The converter shrinks dense slides in three steps, then fails.
- Every slide ends with a `::: notes` block: what the speaker adds, not a repeat of the slide. Notes carry the depth: 40 to 120 words, with mechanisms, edge cases, and file and function names.
- Order: goal, concepts, kernel code walk, commands, lab slide, "Key takeaways", then "Quiz" with five questions and the answers in the notes.
- Callouts: `::: note`, `::: warning`, `::: embedded`, `::: older` (the theme adds the label), also `::: security`. Two columns: `:::: columns` with `::: column` inside.
- Listings from the repository: `<!-- include: src/07-tinyfs-kernel/step4/file.c:10-30 lang=c -->`, alone on its line. Short kernel excerpts are typed in a fence with a first comment line that names the file; keep them faithful and mark cuts with `/* ... */`.

## Figures

| Source | Use |
|---|---|
| `diagrams/mermaid/DNN-N-name.mmd` | sequence, class (object), state, flowchart |
| `diagrams/graphviz/DNN-N-name.dot` | trees and block diagrams, left to right |
| `diagrams/svg/DNN-N-name.svg` | hand-drawn illustration: layouts, annotated files, queues |
| `diagrams/charts/DNN-N-name.py` | matplotlib chart from `results/`, writes `diagrams/svg/DNN-N-name.svg`; keep both |

Reference a figure alone on its line, with its ID first: `![D04-1. Buffered read, cache hit and miss](../diagrams/mermaid/D04-1-buffered-read.mmd)`. The caption doubles as the text description. Slides are 16:9 and a figure gets about 300 × 130 mm: prefer wide layouts. At most 6 participants and 14 messages in a sequence diagram. SVG: `viewBox` around 1200 × 500, font `DejaVu Sans`, text of at least 15 px, only basic shapes and `<text>` (WeasyPrint renders it: no `foreignObject`, no CSS filters). Palette: text #1d2433, lines #4a6fa5, fills #eef3fb (blue), #fff4e0 (amber), #dff3e4 (green), #fcf1f1 (red), #f6f2fb (violet). Never use color as the only carrier of meaning.

## Facts

- US technical English, active voice, short sentences. Define a term or acronym at first use.
- Every claim about kernel behavior is checked in the 7.4 source and cites a file and a function, never a line number. Do not rely on memory: interfaces changed a lot between 6.12 and 7.4.
- Command output is real and comes from the lab VM; say so in the notes. Never invent output, measurements, commit IDs, or CVE numbers. Say so when something was not run.
- Numbers from the VM are labeled as such, and are never used to rank schedulers for real hardware.
- Figures and text are original.

## Labs: `labs/labNN/`

`README.md` (objective, time, environment, steps, expected result, questions), `start/`, `solution/` with `README.md` (answers), and `check.sh`. `check.sh` runs as root in the lab VM from `/work`, verifies the solution, prints what it checks, and exits non-zero on failure, in about a minute. Optional `vm.env` holds `VM_*` variables.

## Code

C in kernel style (tabs), SPDX header (GPL-2.0-only for kernel code, BSD-3-Clause or GPL-2.0-only for the rest), a header comment that says what the file teaches. No warnings with `-Wall -Wextra` (user) or `W=1` (kernel). Every directory has a `Makefile`; `src/Makefile` builds them all.

## Commands

```sh
docker/lab/run.sh 'uname -r'                              # in the VM, debug kernel (KASAN, lockdep)
VM_KERNEL=perf VM_NAME=x docker/lab/run.sh '...'          # performance kernel, own output directory
docker/lab/run.sh -c 'make -C src/08-ramblk-kernel'       # in the container only
python3 tools/md2pdf.py --module NN --check
tools/docker-pdf.sh --module NN --layout slides -o book/NN.pdf      # fails on overflow
pdftoppm -r 50 -png book/NN.pdf build/NN && montage build/NN-*.png -tile 5x -geometry +6+6 build/mNN.png
```

Look at the contact sheet: small, clipped, or overlapping figures are defects. Delete `book/NN.pdf` afterwards.
