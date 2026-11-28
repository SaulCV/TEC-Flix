#!/usr/bin/env bash
# Prueba de estrés: sube los usuarios por escalones hasta que Tecflix "cae".
# Caída = más de 1 % de errores o p95 mayor a 1000 ms.
#
# Uso:  tests/load/correr-estres.sh 2-servidores
#       tests/load/correr-estres.sh 1-servidor
set -euo pipefail

MODO="${1:?Indica el modo: 1-servidor o 2-servidores}"
ESCALONES="${ESCALONES:-25 50 100 200 400 800 1600}"
DURACION="${DURACION:-60s}"
CARPETA="$(cd "$(dirname "$0")" && pwd)"
SALIDA="$CARPETA/resultados/$MODO"
mkdir -p "$SALIDA"

CSV="$CARPETA/resultados/resumen.csv"
[ -f "$CSV" ] || echo "modo,usuarios,peticiones_por_s,p50_ms,p95_ms,p99_ms,errores_pct,cayo" > "$CSV"

for VUS in $ESCALONES; do
  echo "=== $MODO: $VUS usuarios durante $DURACION ==="
  docker run --rm -i --user "$(id -u):$(id -g)" --network "${RED:-deploy_default}" -e HOST="${HOST:-nginx}" \
    -v "$CARPETA:/scripts" \
    -e VUS="$VUS" -e DURACION="$DURACION" \
    grafana/k6 run --quiet \
      --summary-export "/scripts/resultados/$MODO/$VUS.json" \
      /scripts/escenario.js > /dev/null || true

  FILA=$(python3 - "$SALIDA/$VUS.json" "$MODO" "$VUS" <<'PY'
import json, sys
datos = json.load(open(sys.argv[1]))["metrics"]
dur = datos["http_req_duration"]
err = datos["http_req_failed"]["value"] * 100
rps = datos["http_reqs"]["rate"]
cayo = "si" if err > 1 or dur["p(95)"] > 1000 else "no"
print(f'{sys.argv[2]},{sys.argv[3]},{rps:.1f},{dur["p(50)"]:.1f},{dur["p(95)"]:.1f},{dur["p(99)"]:.1f},{err:.2f},{cayo}')
PY
)
  echo "$FILA" | tee -a "$CSV"

  if [[ "$FILA" == *",si" ]]; then
    echo ">>> Límite de caída para $MODO: $VUS usuarios"
    break
  fi
  sleep 15   # deja que el sistema se recupere entre escalones
done
