INSERT INTO roles(code,name) VALUES ('teacher','教师'),('staff','校内其他人员') ON CONFLICT DO NOTHING;
-- Add only. Never reset vehicle state or move historical orders.
INSERT INTO stations(id,campus,code,name,enabled) VALUES
(6,'main','HN-6','东门',1),
(7,'main','HN-7','西门',1),
(8,'main','HN-8','西二门',1),
(9,'main','HN-9','风雨操场',1),
(10,'main','HN-10','篮球场',1),
(11,'main','HN-11','田径场',1),
(12,'main','HN-12','建筑学馆',1),
(13,'main','HN-13','文法学馆',1),
(14,'main','HN-14','图书馆',1),
(15,'main','HN-15','信息学馆',1),
(16,'main','HN-16','生命学馆',1),
(17,'main','HN-17','杏坛',1),
(18,'main','HN-18','食堂',1),
(19,'main','HN-19','1号教学楼',1),
(20,'main','HN-20','一舍',1),
(21,'main','HN-21','二舍',1),
(22,'main','HN-22','三舍',1),
(23,'main','HN-23','四舍',1),
(24,'main','HN-24','五舍',1)
ON CONFLICT DO NOTHING;
INSERT INTO carts(id,code,station_id,status)
SELECT i,'MR-'||lpad(i::text,2,'0'),1,'available' FROM generate_series(4,40) i
ON CONFLICT DO NOTHING;
SELECT setval(pg_get_serial_sequence('stations','id'),(SELECT max(id) FROM stations));
SELECT setval(pg_get_serial_sequence('carts','id'),(SELECT max(id) FROM carts));

-- Keep the specific action, without copying notes, access codes or chat text.
CREATE OR REPLACE FUNCTION mr_order_notice() RETURNS trigger LANGUAGE plpgsql AS $$
DECLARE
  op text;
  helper_name text;
  trip jsonb;
BEGIN
  IF NEW.aggregate_type='order' THEN
    op := CASE WHEN NEW.payload->'order' ? 'previousDate' THEN 'reschedule'
               ELSE NEW.payload->>'operation' END;
    IF op IN ('help','leave') THEN
      SELECT login_name INTO helper_name FROM users WHERE id=(NEW.payload->>'helperId')::bigint;
    END IF;
    SELECT jsonb_build_object('date',service_day,'slot',slot,'durationSlots',duration_slots,
                              'cart',COALESCE(cart_id,(NEW.payload->'order'->>'releasedCart')::bigint,0))
      INTO trip FROM orders WHERE id=NEW.aggregate_id::bigint;
    INSERT INTO notifications(user_id,order_id,event_type,payload)
    SELECT user_id,id,NEW.event_type,trip || jsonb_build_object('operation',op,'helperName',helper_name,'state',state,'revision',revision)
      FROM orders WHERE id=NEW.aggregate_id::bigint
    UNION ALL SELECT user_id,order_id,NEW.event_type,trip || jsonb_build_object('operation',op,'helperName',helper_name,'orderId',order_id)
      FROM helpers WHERE order_id=NEW.aggregate_id::bigint AND state='joined';
  END IF;
  RETURN NEW;
END $$;

-- Retire the previous release's review guard without deleting historical data.
DO $$
BEGIN
  IF EXISTS (SELECT 1 FROM pg_trigger WHERE tgrelid='tickets'::regclass
             AND tgname='verify_ticket_review' AND tgfoid=to_regprocedure('mr_check_review()')) THEN
    DROP TRIGGER verify_ticket_review ON tickets;
    DROP FUNCTION mr_check_review();
  END IF;
END $$;

ALTER TABLE helpers ADD COLUMN IF NOT EXISTS phone varchar(11);
DO $$ BEGIN
  IF EXISTS (SELECT FROM pg_constraint WHERE conrelid='orders'::regclass AND conname='chk_orders_slots' AND pg_get_constraintdef(oid) LIKE '%20%') THEN
    ALTER TABLE orders DROP CONSTRAINT chk_orders_slots, ADD CONSTRAINT chk_orders_slots CHECK (slot >= 0 AND slot < 28 AND duration_slots > 0 AND slot + duration_slots <= 28);
  END IF;
END $$;
DO $$ BEGIN
  IF EXISTS (SELECT FROM pg_constraint WHERE conrelid='cart_slots'::regclass AND conname='chk_cart_slots_slot' AND pg_get_constraintdef(oid) LIKE '%20%') THEN
    ALTER TABLE cart_slots DROP CONSTRAINT chk_cart_slots_slot, ADD CONSTRAINT chk_cart_slots_slot CHECK (slot >= 0 AND slot < 28);
  END IF;
END $$;
DO $$ BEGIN
  IF EXISTS (SELECT FROM pg_constraint WHERE conrelid='user_slots'::regclass AND conname='chk_user_slots_slot' AND pg_get_constraintdef(oid) LIKE '%20%') THEN
    ALTER TABLE user_slots DROP CONSTRAINT chk_user_slots_slot, ADD CONSTRAINT chk_user_slots_slot CHECK (slot >= 0 AND slot < 28);
  END IF;
END $$;
DO $$ BEGIN
  IF EXISTS (SELECT FROM pg_constraint WHERE conrelid='waitlist'::regclass AND conname='chk_waitlist_slots' AND pg_get_constraintdef(oid) LIKE '%20%') THEN
    ALTER TABLE waitlist DROP CONSTRAINT chk_waitlist_slots, ADD CONSTRAINT chk_waitlist_slots CHECK (slot >= 0 AND slot < 28 AND duration_slots > 0 AND slot + duration_slots <= 28);
  END IF;
END $$;
