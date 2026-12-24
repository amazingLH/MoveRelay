"""Install business tables alongside the existing relay knowledge database."""
import os
from pathlib import Path
import subprocess as sp

stack = Path(__file__).resolve().parent

def install():
    config = dict(line.split("=", 1) for line in (stack / ".env").read_text().splitlines()
                  if line.startswith("MR_") and "=" in line)
    env = dict(os.environ, MR_APP_SECRET=config["MR_DB_PASSWORD"])
    def sql(db, script):
        sp.run(["docker", "compose", "exec", "-T", "-e", "MR_APP_SECRET", "knowledge-db",
                "psql", "-X", "-q", "-v", "ON_ERROR_STOP=1", "-U", "postgres", "-d", db],
               input=script.encode("utf8"), cwd=stack, env=env, check=True)
    sql("postgres", r"""
SELECT 'CREATE ROLE mr_local LOGIN' WHERE NOT EXISTS
 (SELECT FROM pg_roles WHERE rolname='mr_local') \gexec
\getenv secret MR_APP_SECRET
ALTER ROLE mr_local PASSWORD :'secret';
SELECT 'CREATE DATABASE moverelay_dev' WHERE NOT EXISTS
 (SELECT FROM pg_database WHERE datname='moverelay_dev') \gexec
""")
    scripts = sorted((stack.parent / "db/postgres").glob("00*.sql"))
    if len(scripts) != 2:
        raise RuntimeError("Missing PostgreSQL migrations")
    scripts.append(stack.parent / "db/postgres/hunnan.sql")
    sql("moverelay_dev", "BEGIN; SET LOCAL TIME ZONE 'UTC';\n" +
        "\n".join(s.read_text(encoding="utf8") for s in scripts) + """
REVOKE CREATE ON SCHEMA public FROM PUBLIC;
GRANT USAGE ON SCHEMA public TO mr_local;
GRANT SELECT,INSERT,UPDATE,DELETE ON ALL TABLES IN SCHEMA public TO mr_local;
GRANT USAGE,SELECT ON ALL SEQUENCES IN SCHEMA public TO mr_local;
COMMIT;
""")

if __name__ == "__main__":
    install()
