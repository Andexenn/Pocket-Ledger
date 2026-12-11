#!/usr/bin/env bash
set -euo pipefail

BASE="${BASE:-http://127.0.0.1:8848}"
failures=0

request() {
    local method=$1
    local path=$2
    local body=${3:-}
    if [[ -n "$body" ]]; then
        curl -sS -X "$method" "$BASE$path" \
            -H 'Content-Type: application/json' -d "$body" \
            -w $'\n%{http_code}'
    else
        curl -sS -X "$method" "$BASE$path" -w $'\n%{http_code}'
    fi
}

check_status() {
    local label=$1
    local expected=$2
    local actual=$3
    if [[ "$actual" == "$expected" ]]; then
        echo "PASS $label -> $actual"
    else
        echo "FAIL $label -> expected $expected, got $actual"
        failures=$((failures + 1))
    fi
}

json_field() {
    python3 -c "import json,sys; d=json.load(sys.stdin); print(d$1)" <<<"$2"
}

response=$(request GET /api/health)
body=${response%$'\n'*}
status=${response##*$'\n'}
check_status "health" 200 "$status"

account_body='{"name":"HTTP Cash","balance":1000}'
response=$(request POST /api/accounts "$account_body")
body=${response%$'\n'*}
status=${response##*$'\n'}
check_status "create account" 201 "$status"
account_id=$(json_field "['data']['id']" "$body")
echo "account=$account_id"

response=$(request POST /api/transactions \
    "{\"accountId\":\"$account_id\",\"category\":\"food\",\"amount\":-250,\"note\":\"lunch\"}")
body=${response%$'\n'*}
status=${response##*$'\n'}
check_status "create transaction" 201 "$status"
transaction_id=$(json_field "['data']['id']" "$body")

response=$(request GET "/api/accounts/$account_id")
body=${response%$'\n'*}
status=${response##*$'\n'}
check_status "account with transactions" 200 "$status"
listed=$(json_field "['data']['transactions'][0]['id']" "$body")
if [[ "$listed" == "$transaction_id" ]]; then
    echo "PASS transaction is listed"
else
    echo "FAIL transaction listing: expected $transaction_id, got $listed"
    failures=$((failures + 1))
fi

response=$(request POST /api/transactions \
    '{"accountId":"missing","category":"food","amount":-1}')
body=${response%$'\n'*}
status=${response##*$'\n'}
check_status "unknown account" 404 "$status"
code=$(json_field "['data']['code']" "$body")
[[ "$code" == "unknown_account" ]] || { echo "FAIL error code $code"; failures=$((failures + 1)); }

response=$(request POST /api/transactions \
    "{\"accountId\":\"$account_id\",\"category\":\"food\",\"amount\":0}")
body=${response%$'\n'*}
status=${response##*$'\n'}
check_status "invalid amount" 400 "$status"
code=$(json_field "['data']['code']" "$body")
[[ "$code" == "invalid_amount" ]] || { echo "FAIL error code $code"; failures=$((failures + 1)); }

response=$(request POST /api/transactions \
    "{\"accountId\":\"$account_id\",\"category\":\"food\",\"amount\":-5000}")
body=${response%$'\n'*}
status=${response##*$'\n'}
check_status "insufficient funds" 409 "$status"
code=$(json_field "['data']['code']" "$body")
[[ "$code" == "insufficient_funds" ]] || { echo "FAIL error code $code"; failures=$((failures + 1)); }

request_id=$(json_field "['meta']['requestId']" "$body")
[[ -n "$request_id" ]] || { echo "FAIL missing request id"; failures=$((failures + 1)); }

if (( failures > 0 )); then
    echo "$failures HTTP check(s) failed"
    exit 1
fi
echo "All HTTP checks passed"
