-- Development/test only; execute as PostgreSQL superuser.
CREATE ROLE ldm_test LOGIN PASSWORD 'ldm_test_local_only';
CREATE DATABASE ldm_test OWNER ldm_test;
