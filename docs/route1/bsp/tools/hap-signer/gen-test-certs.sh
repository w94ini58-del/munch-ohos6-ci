#!/bin/bash
# gen-test-certs.sh — 生成 munch R1 离线自测用 P-256 证书链（自签测试 CA，禁止上真机/正式发布）
# 链：root CA (self-signed, CA:TRUE) -> sub CA (root 签, CA:TRUE) -> app/prof leaf (sub 签, CA:FALSE)
# 产物落本目录 certs/，随快照入库。工具链/产物均在持久卷，不碰 /tmp、不依赖 /usr apt。
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
C="$HERE/certs"
mkdir -p "$C"
cd "$C"

CUR=$(date +%Y%m%d%H%M%SZ)
DAYS_ROOT=3650
DAYS_SUB=1825
DAYS_LEAF=825

# --- root CA ---
openssl ecparam -genkey -name prime256v1 -noout -out dijun_root_ca.key.pem
openssl req -new -x509 -key dijun_root_ca.key.pem -sha256 -days $DAYS_ROOT \
  -subj "/CN=MUNCH-R1-TEST-ROOT-CA/O=munch-r1/C=CN" \
  -addext "basicConstraints=CA:TRUE" \
  -addext "keyUsage=keyCertSign,cRLSign" \
  -out dijun_root_ca.cert.pem

# --- sub CA (root 签) ---
openssl ecparam -genkey -name prime256v1 -noout -out dijun_sub_ca.key.pem
openssl req -new -key dijun_sub_ca.key.pem -sha256 \
  -subj "/CN=MUNCH-R1-TEST-SUB-CA/O=munch-r1/C=CN" -out sub.csr
openssl x509 -req -in sub.csr -CA dijun_root_ca.cert.pem -CAkey dijun_root_ca.key.pem \
  -CAcreateserial -days $DAYS_SUB -sha256 \
  -extfile <(printf "basicConstraints=CA:TRUE\nkeyUsage=keyCertSign,cRLSign\n") \
  -out dijun_sub_ca.cert.pem

# --- app signing leaf (sub 签) ---
openssl ecparam -genkey -name prime256v1 -noout -out dijun_app_signing.key.pem
openssl req -new -key dijun_app_signing.key.pem -sha256 \
  -subj "/CN=munch-app-signing/O=munch-r1/C=CN" -out app.csr
openssl x509 -req -in app.csr -CA dijun_sub_ca.cert.pem -CAkey dijun_sub_ca.key.pem \
  -CAcreateserial -days $DAYS_LEAF -sha256 \
  -extfile <(printf "basicConstraints=CA:FALSE\nkeyUsage=digitalSignature\n") \
  -out dijun_app_signing.cert.pem

# --- profile signing leaf (sub 签) ---
openssl ecparam -genkey -name prime256v1 -noout -out dijun_profile_signing.key.pem
openssl req -new -key dijun_profile_signing.key.pem -sha256 \
  -subj "/CN=munch-profile-signing/O=munch-r1/C=CN" -out prof.csr
openssl x509 -req -in prof.csr -CA dijun_sub_ca.cert.pem -CAkey dijun_sub_ca.key.pem \
  -CAcreateserial -days $DAYS_LEAF -sha256 \
  -extfile <(printf "basicConstraints=CA:FALSE\nkeyUsage=digitalSignature\n") \
  -out dijun_profile_signing.cert.pem

rm -f *.csr *.srl
echo "=== generated certs ==="
ls -l *.pem
echo "=== chain check (app -> sub -> root) ==="
openssl verify -CAfile dijun_root_ca.cert.pem -untrusted dijun_sub_ca.cert.pem dijun_app_signing.cert.pem
openssl verify -CAfile dijun_root_ca.cert.pem -untrusted dijun_sub_ca.cert.pem dijun_profile_signing.cert.pem
