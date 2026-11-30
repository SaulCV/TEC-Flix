#!/usr/bin/env bash
# Crea el replica set rs0 con los 3 nodos repartidos en las 2 computadoras.
# Ejecutar en la computadora A, con ambas máquinas levantadas.
set -euo pipefail
cd "$(dirname "$0")"
source .env

docker compose -f maquina-a.yml exec -T mongo1 mongosh --port 27101 --quiet --eval "
try {
  rs.status();
  print('Replica set rs0 ya inicializado');
} catch (e) {
  rs.initiate({
    _id: 'rs0',
    members: [
      { _id: 0, host: '${MACHINE_A_IP}:27101' },
      { _id: 1, host: '${MACHINE_A_IP}:27102' },
      { _id: 2, host: '${MACHINE_B_IP}:27103' },
    ],
  });
  print('Replica set rs0 creado');
}"
