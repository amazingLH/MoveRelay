SELECT current_database(), current_user, version();
SELECT count(*) AS tables FROM information_schema.tables WHERE table_schema='public';
SELECT count(*) AS carts FROM carts;
SELECT count(*) AS stations FROM stations;
SELECT count(*) AS roles FROM roles;
