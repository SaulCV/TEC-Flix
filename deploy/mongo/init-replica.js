// Crea el replica set rs0 la primera vez; si ya existe, no hace nada
try {
  rs.status();
  print("Replica set rs0 ya inicializado");
} catch (e) {
  rs.initiate({
    _id: "rs0",
    members: [
      { _id: 0, host: "mongo1:27017" },
      { _id: 1, host: "mongo2:27017" },
      { _id: 2, host: "mongo3:27017" },
    ],
  });
  print("Replica set rs0 creado");
}
