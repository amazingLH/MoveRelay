INSERT INTO roles (code, name) VALUES
  ('student', '学生'),
  ('volunteer', '志愿者'),
  ('teacher', '教师'),
  ('staff', '校内其他人员'),
  ('admin', '管理员') ON CONFLICT DO NOTHING;

INSERT INTO stations (id, campus, code, name, enabled) VALUES
  (1, 'main', 'SOUTH_GATE', '南门', 1),
  (2, 'main', 'SONG_DORM', '松园宿舍', 1),
  (3, 'main', 'ZHU_DORM', '竹园宿舍', 1),
  (4, 'main', 'PARCEL_STATION', '快递站', 1),
  (5, 'main', 'NORTH_GATE', '北门', 1) ON CONFLICT DO NOTHING;

INSERT INTO carts (id, code, station_id, status) VALUES
  (1, 'MR-01', 1, 'available'),
  (2, 'MR-02', 1, 'available'),
  (3, 'MR-03', 1, 'available') ON CONFLICT DO NOTHING;

SELECT setval(pg_get_serial_sequence('stations','id'),(SELECT max(id) FROM stations));
SELECT setval(pg_get_serial_sequence('carts','id'),(SELECT max(id) FROM carts));
