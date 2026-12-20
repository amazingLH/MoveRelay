-- Idempotent, anonymized reference data only. No users or credentials are created.
SET NAMES utf8mb4;
SET time_zone = '+00:00';
USE moverelay_dev;

INSERT INTO roles (code, name) VALUES
  ('student', '学生'),
  ('volunteer', '志愿者'),
  ('admin', '管理员') AS seed
ON DUPLICATE KEY UPDATE name = seed.name;

INSERT INTO stations (id, campus, code, name, enabled) VALUES
  (1, 'main', 'SOUTH_GATE', '南门', 1),
  (2, 'main', 'SONG_DORM', '松园宿舍', 1),
  (3, 'main', 'ZHU_DORM', '竹园宿舍', 1),
  (4, 'main', 'PARCEL_STATION', '快递站', 1),
  (5, 'main', 'NORTH_GATE', '北门', 1) AS seed
ON DUPLICATE KEY UPDATE campus = seed.campus, name = seed.name, enabled = seed.enabled;

INSERT INTO carts (id, code, station_id, status) VALUES
  (1, 'MR-01', 1, 'available'),
  (2, 'MR-02', 1, 'available'),
  (3, 'MR-03', 1, 'available') AS seed
ON DUPLICATE KEY UPDATE code = seed.code, station_id = seed.station_id;
