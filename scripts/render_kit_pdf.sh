#!/usr/bin/env bash
# Renders the kit guides in docs/archive/legacy-bringup/kit/ to PDF with headless Google Chrome
# (AKN-1604, AKN-1606, AKN-1608, ADR-0045): wiring.html, assembly.html (route A) and
# assembly-b.html (route B) -> PDFs of the same name. The two assembly guides are generated
# first by scripts/gen_kit_assembly.py and scripts/gen_kit_assembly_b.py. All HTML files are
# self-contained: no network access.
#
# Usage:  scripts/render_kit_pdf.sh
#         CHROME=/path/to/chrome scripts/render_kit_pdf.sh
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CHROME="${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}"
DIR="${REPO}/docs/archive/legacy-bringup/kit"

if [[ ! -x "${CHROME}" ]]; then
    echo "ERROR: Chrome not found at '${CHROME}'; set CHROME to its executable." >&2
    exit 1
fi

python3 "${REPO}/scripts/gen_kit_assembly.py"
python3 "${REPO}/scripts/gen_kit_assembly_b.py"

for name in wiring assembly assembly-b; do
    src="${DIR}/${name}.html"
    out="${DIR}/${name}.pdf"
    # NOTE: file:// URLs need spaces percent-encoded; the repo path contains one.
    url="file://${src// /%20}"
    "${CHROME}" --headless=new --disable-gpu --no-pdf-header-footer \
        --print-to-pdf="${out}" "${url}"
    echo "wrote ${out}"
done
