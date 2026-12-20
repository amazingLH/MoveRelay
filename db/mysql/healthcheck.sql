-- Read-only checks for the isolated development schema.
USE moverelay_dev;
SELECT 'tables' AS check_name, COUNT(*) AS actual, 17 AS expected
FROM information_schema.tables WHERE table_schema = 'moverelay_dev';
SELECT 'roles' AS check_name, COUNT(*) AS actual, 3 AS expected FROM roles;
SELECT 'stations' AS check_name, COUNT(*) AS actual, 5 AS expected FROM stations;
SELECT 'carts' AS check_name, COUNT(*) AS actual, 3 AS expected FROM carts;
EXPLAIN SELECT order_id FROM waitlist
  WHERE service_day = '2030-01-02' AND slot = 2 AND status = 'waiting'
  ORDER BY sequence LIMIT 1;
EXPLAIN SELECT id FROM orders WHERE user_id = 1 ORDER BY created_at, id LIMIT 20;
