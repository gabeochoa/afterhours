#!/bin/bash

# Script to check that plugins only use public APIs
# Scans src/plugins/ for violations

set -e
cd "$(dirname "$0")"

PLUGIN_DIR="src/plugins"
VIOLATIONS=0
if [ ! -d "$PLUGIN_DIR" ]; then echo "FAIL: $PLUGIN_DIR missing (cwd=$(pwd)); refusing vacuous pass - fix: run from repo root or fix PLUGIN_DIR" >&2; exit 2; fi
SCANNED=$(find "$PLUGIN_DIR" -name "*.h" -type f | wc -l | tr -d " ")
if [ "$SCANNED" -eq 0 ]; then echo "FAIL: scanned 0 plugin headers; refusing vacuous pass" >&2; exit 2; fi
echo "Scanning $SCANNED plugin headers"

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

echo "Checking plugin API boundaries..."

# Check for direct includes of entity_helper.h
echo "Checking for direct entity_helper.h includes..."
while IFS= read -r file; do
  if grep -q '#include.*entity_helper\.h' "$file"; then
    echo -e "${RED}VIOLATION:${NC} $file includes entity_helper.h directly"
    echo "  Use 'ecs.h' instead"
    grep -n '#include.*entity_helper\.h' "$file" | sed 's/^/    /'
    VIOLATIONS=$((VIOLATIONS + 1))
  fi
done < <(find "$PLUGIN_DIR" -name "*.h" -type f)

# Check for direct access to private members
echo ""
echo "Checking for direct access to private EntityHelper members..."

PRIVATE_MEMBERS=(
  "EntityHelper::singletonMap"
  "EntityHelper::entities_DO_NOT_USE"
  "EntityHelper::permanent_ids"
  "EntityHelper::temp_entities"
  "EntityHelper::get\\(\\)\\.singletonMap"
  "EntityHelper::get\\(\\)\\.entities_DO_NOT_USE"
  "EntityHelper::get\\(\\)\\.permanent_ids"
  "EntityHelper::get\\(\\)\\.temp_entities"
)

for member in "${PRIVATE_MEMBERS[@]}"; do
  while IFS= read -r file; do
    if grep -q "$member" "$file"; then
      echo -e "${RED}VIOLATION:${NC} $file accesses private member: $member"
      grep -n "$member" "$file" | sed 's/^/    /'
      VIOLATIONS=$((VIOLATIONS + 1))
    fi
  done < <(find "$PLUGIN_DIR" -name "*.h" -type f)
done

# Check for includes of internal/private headers
echo ""
echo "Checking for includes of internal/private headers..."
while IFS= read -r file; do
  if grep -q '#include.*\(internal\|private\)' "$file"; then
    echo -e "${RED}VIOLATION:${NC} $file includes internal/private header"
    grep -n '#include.*\(internal\|private\)' "$file" | sed 's/^/    /'
    VIOLATIONS=$((VIOLATIONS + 1))
  fi
done < <(find "$PLUGIN_DIR" -name "*.h" -type f)

# The external plugin example has to obey the rules its README teaches.
# It may include ecs.h, plugin.h, its own headers and the standard
# library -- nothing else from afterhours, and no relative path back
# into the library, since a copied folder wouldn't have one.
echo ""
echo "Checking the external plugin example..."
EXTERNAL_DIR="examples/catalog/plugins/external_plugin/weather"
if [ ! -d "$EXTERNAL_DIR" ]; then echo "FAIL: $EXTERNAL_DIR missing; refusing vacuous pass" >&2; exit 2; fi
EXTERNAL_SCANNED=$(find "$EXTERNAL_DIR" -name "*.h" -type f | wc -l | tr -d " ")
if [ "$EXTERNAL_SCANNED" -eq 0 ]; then echo "FAIL: scanned 0 external plugin headers; refusing vacuous pass" >&2; exit 2; fi
echo "Scanning $EXTERNAL_SCANNED external plugin headers"
while IFS= read -r file; do
  while IFS= read -r include; do
    case "$include" in
      '<afterhours/src/ecs.h>'|'<afterhours/src/plugin.h>') ;;
      '<afterhours/'*|'"../'*)
        echo -e "${RED}VIOLATION:${NC} $file includes $include"
        echo "  An external plugin gets ecs.h, plugin.h, its own headers and std"
        VIOLATIONS=$((VIOLATIONS + 1))
        ;;
      *) ;;
    esac
  done < <(sed -n 's/^[[:space:]]*#include[[:space:]]*\([<"][^>"]*[>"]\).*/\1/p' "$file")
  for member in "singletonMap" "entities_DO_NOT_USE" "permanent_ids" "temp_entities"; do
    if grep -q "\.$member\|->$member\|::$member" "$file"; then
      echo -e "${RED}VIOLATION:${NC} $file accesses private member: $member"
      grep -n "$member" "$file" | sed 's/^/    /'
      VIOLATIONS=$((VIOLATIONS + 1))
    fi
  done
done < <(find "$EXTERNAL_DIR" -name "*.h" -type f)

# Summary
echo ""
if [ $VIOLATIONS -eq 0 ]; then
  echo -e "${GREEN}✓ All plugins comply with API boundaries${NC}"
  exit 0
else
  echo -e "${RED}✗ Found $VIOLATIONS violation(s)${NC}"
  echo ""
  echo "See PLUGIN_API.md for allowed APIs and patterns."
  exit 1
fi

