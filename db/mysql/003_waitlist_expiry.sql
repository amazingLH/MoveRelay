USE moverelay_dev;
SET NAMES utf8mb4;
DROP PROCEDURE IF EXISTS mr_upgrade3;
DELIMITER //
CREATE PROCEDURE mr_upgrade3()
BEGIN
 IF NOT EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema=DATABASE() AND table_name='orders' AND column_name='pickup_deadline') THEN ALTER TABLE orders ADD COLUMN pickup_deadline DATETIME(6); END IF;
 IF NOT EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema=DATABASE() AND table_name='orders' AND column_name='helper_limit') THEN ALTER TABLE orders ADD COLUMN helper_limit TINYINT NOT NULL DEFAULT 1; END IF;
 IF NOT EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema=DATABASE() AND table_name='orders' AND column_name='meeting_note') THEN ALTER TABLE orders ADD COLUMN meeting_note VARCHAR(160); END IF;
 IF NOT EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema=DATABASE() AND table_name='orders' AND column_name='confirm_required') THEN ALTER TABLE orders ADD COLUMN confirm_required BOOLEAN NOT NULL DEFAULT 0; END IF;
 IF NOT EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema=DATABASE() AND table_name='waitlist' AND column_name='alternative_slots') THEN ALTER TABLE waitlist ADD COLUMN alternative_slots JSON; END IF;
 IF NOT EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema=DATABASE() AND table_name='waitlist' AND column_name='confirm_deadline') THEN ALTER TABLE waitlist ADD COLUMN confirm_deadline DATETIME(6); END IF;
 IF EXISTS(SELECT 1 FROM information_schema.statistics WHERE table_schema=DATABASE() AND table_name='helpers' AND index_name='uq_helpers_active_order') THEN DROP INDEX uq_helpers_active_order ON helpers; END IF;
 IF NOT EXISTS(SELECT 1 FROM information_schema.statistics WHERE table_schema=DATABASE() AND table_name='orders' AND index_name='idx_orders_expiry') THEN CREATE INDEX idx_orders_expiry ON orders(state,pickup_deadline,id); END IF;
 IF NOT EXISTS(SELECT 1 FROM information_schema.statistics WHERE table_schema=DATABASE() AND table_name='waitlist' AND index_name='idx_waitlist_confirmation') THEN CREATE INDEX idx_waitlist_confirmation ON waitlist(status,confirm_deadline,order_id); END IF;
 IF EXISTS(SELECT 1 FROM information_schema.table_constraints WHERE constraint_schema=DATABASE() AND table_name='orders' AND constraint_name='chk_orders_state') THEN ALTER TABLE orders DROP CHECK chk_orders_state, ADD CONSTRAINT chk_orders_state_v2 CHECK (state IN ('booked', 'waitlisted', 'confirming', 'picked_up', 'completed', 'cancelled', 'expired')); END IF;
 IF EXISTS(SELECT 1 FROM information_schema.table_constraints WHERE constraint_schema=DATABASE() AND table_name='waitlist' AND constraint_name='chk_waitlist_status') THEN ALTER TABLE waitlist DROP CHECK chk_waitlist_status, ADD CONSTRAINT chk_waitlist_status_v2 CHECK (status IN ('waiting', 'confirming', 'promoted', 'cancelled', 'expired')); END IF;

END//
DELIMITER ;
CALL mr_upgrade3();
DROP PROCEDURE mr_upgrade3;
UPDATE orders SET pickup_deadline=TIMESTAMP(service_day)+INTERVAL (slot*30+15) MINUTE WHERE pickup_deadline IS NULL AND state IN ('booked','waitlisted');
CREATE TABLE IF NOT EXISTS ratings(order_id BIGINT UNSIGNED,author BIGINT UNSIGNED,target BIGINT UNSIGNED,stars TINYINT NOT NULL,PRIMARY KEY(order_id,author,target), CHECK(stars BETWEEN 1 AND 5));
CREATE TABLE IF NOT EXISTS handoffs(order_id BIGINT UNSIGNED PRIMARY KEY,previous_id BIGINT UNSIGNED,confirmed_at DATETIME DEFAULT CURRENT_TIMESTAMP);

DROP TRIGGER IF EXISTS mr_order_notice;
DELIMITER //
CREATE TRIGGER mr_order_notice AFTER INSERT ON outbox FOR EACH ROW
BEGIN
 IF NEW.aggregate_type='order' THEN
 INSERT INTO notifications(user_id,order_id,event_type,payload)
 SELECT user_id,id,NEW.event_type,JSON_OBJECT('state',state,'revision',revision) FROM orders WHERE id=CAST(NEW.aggregate_id AS UNSIGNED)
 UNION ALL SELECT user_id,order_id,NEW.event_type,JSON_OBJECT('orderId',order_id) FROM helpers WHERE order_id=CAST(NEW.aggregate_id AS UNSIGNED) AND state='joined';
 END IF;
END//
DELIMITER ;

CREATE TABLE IF NOT EXISTS tickets(id BIGINT UNSIGNED AUTO_INCREMENT PRIMARY KEY,actor BIGINT UNSIGNED NOT NULL,kind VARCHAR(16) NOT NULL,ref_id BIGINT UNSIGNED NOT NULL,description VARCHAR(240) NOT NULL,status VARCHAR(16) DEFAULT 'open',created_at DATETIME DEFAULT CURRENT_TIMESTAMP,KEY idx_tickets(status,id));
CREATE TABLE IF NOT EXISTS passes(order_id BIGINT UNSIGNED PRIMARY KEY,op VARCHAR(10) NOT NULL,code_hash CHAR(64),expires DATETIME(6));
