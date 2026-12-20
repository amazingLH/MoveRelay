-- MoveRelay MySQL 8.0 schema. Apply only to the isolated development database.
SET NAMES utf8mb4;
SET time_zone = '+00:00';
CREATE DATABASE IF NOT EXISTS moverelay_dev
  CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci;
USE moverelay_dev;

CREATE TABLE IF NOT EXISTS roles (
  code VARCHAR(16) NOT NULL PRIMARY KEY,
  name VARCHAR(32) NOT NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS users (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  login_name VARCHAR(64) NOT NULL UNIQUE,
  display_name VARCHAR(64) NOT NULL,
  password_hash VARCHAR(255) NOT NULL,
  status VARCHAR(16) NOT NULL DEFAULT 'active',
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  updated_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6) ON UPDATE CURRENT_TIMESTAMP(6),
  CONSTRAINT chk_users_status CHECK (status IN ('active', 'disabled'))
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS user_roles (
  user_id BIGINT UNSIGNED NOT NULL,
  role_code VARCHAR(16) NOT NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  PRIMARY KEY (user_id, role_code),
  CONSTRAINT fk_user_roles_user FOREIGN KEY (user_id) REFERENCES users(id),
  CONSTRAINT fk_user_roles_role FOREIGN KEY (role_code) REFERENCES roles(code)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS sessions (
  id CHAR(36) NOT NULL PRIMARY KEY,
  user_id BIGINT UNSIGNED NOT NULL,
  token_hash CHAR(64) NOT NULL UNIQUE,
  expires_at DATETIME(6) NOT NULL,
  revoked_at DATETIME(6) NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  KEY idx_sessions_user_expiry (user_id, expires_at, id),
  CONSTRAINT fk_sessions_user FOREIGN KEY (user_id) REFERENCES users(id)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS stations (
  id INT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  campus VARCHAR(32) NOT NULL DEFAULT 'main',
  code VARCHAR(32) NOT NULL UNIQUE,
  name VARCHAR(64) NOT NULL,
  enabled TINYINT NOT NULL DEFAULT 1,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  CONSTRAINT chk_stations_enabled CHECK (enabled IN (0, 1))
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS carts (
  id INT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  code VARCHAR(32) NOT NULL UNIQUE,
  station_id INT UNSIGNED NOT NULL,
  status VARCHAR(16) NOT NULL DEFAULT 'available',
  revision INT UNSIGNED NOT NULL DEFAULT 1,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  updated_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6) ON UPDATE CURRENT_TIMESTAMP(6),
  KEY idx_carts_station_status (station_id, status, id),
  CONSTRAINT fk_carts_station FOREIGN KEY (station_id) REFERENCES stations(id),
  CONSTRAINT chk_carts_status CHECK (status IN ('available', 'inspection', 'repair', 'disabled'))
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS orders (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  user_id BIGINT UNSIGNED NOT NULL,
  cart_id INT UNSIGNED NULL,
  from_station_id INT UNSIGNED NOT NULL,
  to_station_id INT UNSIGNED NOT NULL,
  service_day DATE NOT NULL,
  slot TINYINT UNSIGNED NOT NULL,
  duration_slots TINYINT UNSIGNED NOT NULL DEFAULT 1,
  state VARCHAR(16) NOT NULL,
  need_helper TINYINT NOT NULL DEFAULT 0,
  revision INT UNSIGNED NOT NULL DEFAULT 1,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  updated_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6) ON UPDATE CURRENT_TIMESTAMP(6),
  cancelled_at DATETIME(6) NULL,
  completed_at DATETIME(6) NULL,
  KEY idx_orders_user_created (user_id, created_at, id),
  KEY idx_orders_day_slot_state (service_day, slot, state, id),
  KEY idx_orders_cart (cart_id),
  CONSTRAINT fk_orders_user FOREIGN KEY (user_id) REFERENCES users(id),
  CONSTRAINT fk_orders_cart FOREIGN KEY (cart_id) REFERENCES carts(id),
  CONSTRAINT fk_orders_from_station FOREIGN KEY (from_station_id) REFERENCES stations(id),
  CONSTRAINT fk_orders_to_station FOREIGN KEY (to_station_id) REFERENCES stations(id),
  CONSTRAINT chk_orders_route CHECK (from_station_id <> to_station_id),
  CONSTRAINT chk_orders_slots CHECK (slot < 20 AND duration_slots > 0 AND slot + duration_slots <= 20),
  CONSTRAINT chk_orders_state CHECK (state IN ('booked', 'waitlisted', 'picked_up', 'completed', 'cancelled', 'expired')),
  CONSTRAINT chk_orders_need_helper CHECK (need_helper IN (0, 1))
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS cart_slots (
  cart_id INT UNSIGNED NOT NULL,
  service_day DATE NOT NULL,
  slot TINYINT UNSIGNED NOT NULL,
  order_id BIGINT UNSIGNED NOT NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  PRIMARY KEY (cart_id, service_day, slot),
  KEY idx_cart_slots_order (order_id),
  CONSTRAINT fk_cart_slots_cart FOREIGN KEY (cart_id) REFERENCES carts(id),
  CONSTRAINT fk_cart_slots_order FOREIGN KEY (order_id) REFERENCES orders(id),
  CONSTRAINT chk_cart_slots_slot CHECK (slot < 20)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS user_slots (
  user_id BIGINT UNSIGNED NOT NULL,
  service_day DATE NOT NULL,
  slot TINYINT UNSIGNED NOT NULL,
  order_id BIGINT UNSIGNED NOT NULL,
  participation VARCHAR(8) NOT NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  PRIMARY KEY (user_id, service_day, slot),
  KEY idx_user_slots_order (order_id),
  CONSTRAINT fk_user_slots_user FOREIGN KEY (user_id) REFERENCES users(id),
  CONSTRAINT fk_user_slots_order FOREIGN KEY (order_id) REFERENCES orders(id),
  CONSTRAINT chk_user_slots_slot CHECK (slot < 20),
  CONSTRAINT chk_user_slots_participation CHECK (participation IN ('owner', 'helper'))
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS waitlist (
  order_id BIGINT UNSIGNED NOT NULL PRIMARY KEY,
  user_id BIGINT UNSIGNED NOT NULL,
  service_day DATE NOT NULL,
  slot TINYINT UNSIGNED NOT NULL,
  duration_slots TINYINT UNSIGNED NOT NULL,
  status VARCHAR(16) NOT NULL DEFAULT 'waiting',
  sequence BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
  skip_reason VARCHAR(255) NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  resolved_at DATETIME(6) NULL,
  UNIQUE KEY uq_waitlist_sequence (sequence),
  KEY idx_waitlist_fifo (service_day, slot, status, sequence),
  KEY idx_waitlist_user (user_id, created_at, order_id),
  CONSTRAINT fk_waitlist_order FOREIGN KEY (order_id) REFERENCES orders(id),
  CONSTRAINT fk_waitlist_user FOREIGN KEY (user_id) REFERENCES users(id),
  CONSTRAINT chk_waitlist_status CHECK (status IN ('waiting', 'promoted', 'cancelled', 'expired')),
  CONSTRAINT chk_waitlist_slots CHECK (slot < 20 AND duration_slots > 0 AND slot + duration_slots <= 20)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS helpers (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  order_id BIGINT UNSIGNED NOT NULL,
  user_id BIGINT UNSIGNED NOT NULL,
  state VARCHAR(16) NOT NULL DEFAULT 'joined',
  joined_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  left_at DATETIME(6) NULL,
  active TINYINT GENERATED ALWAYS AS (IF(state = 'joined', 1, NULL)) VIRTUAL,
  UNIQUE KEY uq_helpers_order_user (order_id, user_id),
  UNIQUE KEY uq_helpers_active_order (order_id, active),
  KEY idx_helpers_user_state (user_id, state, id),
  CONSTRAINT fk_helpers_order FOREIGN KEY (order_id) REFERENCES orders(id),
  CONSTRAINT fk_helpers_user FOREIGN KEY (user_id) REFERENCES users(id),
  CONSTRAINT chk_helpers_state CHECK (state IN ('joined', 'left', 'completed'))
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS messages (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  order_id BIGINT UNSIGNED NOT NULL,
  sender_user_id BIGINT UNSIGNED NOT NULL,
  sequence BIGINT UNSIGNED NOT NULL,
  client_key CHAR(36) NOT NULL,
  body TEXT NOT NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  UNIQUE KEY uq_messages_order_sequence (order_id, sequence),
  UNIQUE KEY uq_messages_client_key (order_id, sender_user_id, client_key),
  KEY idx_messages_history (order_id, id),
  CONSTRAINT fk_messages_order FOREIGN KEY (order_id) REFERENCES orders(id),
  CONSTRAINT fk_messages_sender FOREIGN KEY (sender_user_id) REFERENCES users(id)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS notifications (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  user_id BIGINT UNSIGNED NOT NULL,
  order_id BIGINT UNSIGNED NULL,
  event_type VARCHAR(40) NOT NULL,
  payload JSON NOT NULL,
  read_at DATETIME(6) NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  KEY idx_notifications_user_read (user_id, read_at, id),
  KEY idx_notifications_order (order_id),
  CONSTRAINT fk_notifications_user FOREIGN KEY (user_id) REFERENCES users(id),
  CONSTRAINT fk_notifications_order FOREIGN KEY (order_id) REFERENCES orders(id)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS credit_ledger (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  user_id BIGINT UNSIGNED NOT NULL,
  order_id BIGINT UNSIGNED NULL,
  biz_type VARCHAR(24) NOT NULL,
  biz_key VARCHAR(80) NOT NULL,
  delta INT NOT NULL,
  rule_code VARCHAR(32) NOT NULL,
  reason VARCHAR(255) NOT NULL,
  reference_ledger_id BIGINT UNSIGNED NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  UNIQUE KEY uq_credit_business (user_id, biz_type, biz_key),
  KEY idx_credit_user_created (user_id, created_at, id),
  KEY idx_credit_order (order_id),
  KEY idx_credit_reference (reference_ledger_id),
  CONSTRAINT fk_credit_user FOREIGN KEY (user_id) REFERENCES users(id),
  CONSTRAINT fk_credit_order FOREIGN KEY (order_id) REFERENCES orders(id),
  CONSTRAINT fk_credit_reference FOREIGN KEY (reference_ledger_id) REFERENCES credit_ledger(id),
  CONSTRAINT chk_credit_delta CHECK (delta <> 0)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS idempotency (
  actor_user_id BIGINT UNSIGNED NOT NULL,
  idempotency_key VARCHAR(80) NOT NULL,
  payload_hash CHAR(64) NOT NULL,
  response JSON NOT NULL,
  status_code SMALLINT UNSIGNED NOT NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  PRIMARY KEY (actor_user_id, idempotency_key),
  CONSTRAINT fk_idempotency_user FOREIGN KEY (actor_user_id) REFERENCES users(id),
  CONSTRAINT chk_idempotency_status CHECK (status_code BETWEEN 200 AND 599)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS outbox (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  event_id CHAR(36) NOT NULL UNIQUE,
  event_type VARCHAR(40) NOT NULL,
  aggregate_type VARCHAR(24) NOT NULL,
  aggregate_id VARCHAR(80) NOT NULL,
  payload JSON NOT NULL,
  attempts INT UNSIGNED NOT NULL DEFAULT 0,
  available_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  published_at DATETIME(6) NULL,
  last_error VARCHAR(500) NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  KEY idx_outbox_pending (published_at, available_at, id),
  KEY idx_outbox_aggregate (aggregate_type, aggregate_id, id)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS audit_log (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  actor_user_id BIGINT UNSIGNED NULL,
  action VARCHAR(48) NOT NULL,
  resource_type VARCHAR(32) NOT NULL,
  resource_id VARCHAR(80) NOT NULL,
  request_id CHAR(36) NULL,
  detail JSON NULL,
  created_at DATETIME(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6),
  KEY idx_audit_actor_created (actor_user_id, created_at, id),
  KEY idx_audit_resource (resource_type, resource_id, id),
  CONSTRAINT fk_audit_actor FOREIGN KEY (actor_user_id) REFERENCES users(id)
) ENGINE=InnoDB;
