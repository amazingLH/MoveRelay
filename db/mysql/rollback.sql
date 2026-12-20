-- DANGER: permanently deletes only the isolated moverelay_dev database.
-- Back up and verify the selected host before running. Never substitute a production name.
USE moverelay_dev;
DROP DATABASE IF EXISTS moverelay_dev;
