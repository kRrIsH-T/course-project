#!/bin/bash

###############################################################################
# Quick Test Runner - Run all stress tests
###############################################################################

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

# Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m'

echo -e "${BLUE}════════════════════════════════════════════════════════════${NC}"
echo -e "${BLUE}   Distributed File System - Test Runner${NC}"
echo -e "${BLUE}════════════════════════════════════════════════════════════${NC}\n"

# Check if servers are running
echo -e "${YELLOW}Checking server status...${NC}"

if ! pgrep -x "nameserver" > /dev/null; then
    echo -e "${RED}✗ Name Server is NOT running${NC}"
    echo -e "${YELLOW}Please start the name server first:${NC}"
    echo -e "  cd .."
    echo -e "  ./nameserver"
    exit 1
else
    echo -e "${GREEN}✓ Name Server is running${NC}"
fi

if ! pgrep -x "storageserver" > /dev/null; then
    echo -e "${YELLOW}⚠ Warning: No Storage Server detected${NC}"
    echo -e "${YELLOW}Some tests may fail without a storage server${NC}"
    read -p "Continue anyway? (y/N) " -n 1 -r
    echo
    if [[ ! $REPLY =~ ^[Yy]$ ]]; then
        exit 1
    fi
else
    ss_count=$(pgrep -x "storageserver" | wc -l)
    echo -e "${GREEN}✓ Storage Server(s) running: $ss_count${NC}"
fi

echo -e "\n${BLUE}════════════════════════════════════════════════════════════${NC}\n"

# Menu
echo "Select test suite to run:"
echo "  1) Bash Comprehensive Test (all features)"
echo "  2) Python Stress Test (advanced testing)"
echo "  3) Both (run all tests)"
echo "  4) Quick Smoke Test (basic functionality)"
echo "  q) Quit"
echo

read -p "Enter choice: " choice

case $choice in
    1)
        echo -e "\n${BLUE}Running Bash Comprehensive Test...${NC}\n"
        chmod +x comprehensive_stress_test.sh
        ./comprehensive_stress_test.sh
        exit_code=$?
        ;;
    2)
        echo -e "\n${BLUE}Running Python Stress Test...${NC}\n"
        if ! command -v python3 &> /dev/null; then
            echo -e "${RED}Python 3 not found!${NC}"
            exit 1
        fi
        python3 stress_test.py
        exit_code=$?
        ;;
    3)
        echo -e "\n${BLUE}Running All Tests...${NC}\n"
        
        echo -e "${YELLOW}[1/2] Bash Comprehensive Test${NC}"
        chmod +x comprehensive_stress_test.sh
        ./comprehensive_stress_test.sh
        bash_exit=$?
        
        echo -e "\n${YELLOW}[2/2] Python Stress Test${NC}"
        if command -v python3 &> /dev/null; then
            python3 stress_test.py
            python_exit=$?
        else
            echo -e "${RED}Python 3 not found, skipping Python tests${NC}"
            python_exit=0
        fi
        
        # Combined exit code
        if [ $bash_exit -eq 0 ] && [ $python_exit -eq 0 ]; then
            exit_code=0
        else
            exit_code=1
        fi
        ;;
    4)
        echo -e "\n${BLUE}Running Quick Smoke Test...${NC}\n"
        
        # Quick smoke test - just verify basic operations
        echo -e "${YELLOW}Testing basic operations...${NC}"
        
        test_passed=0
        test_failed=0
        
        # Test 1: CREATE
        echo "Test 1: CREATE file"
        result=$(echo "CREATE smoke_test.txt" | timeout 2 ../client 2>&1 <<EOF
smoke_user
EOF
)
        if echo "$result" | grep -qi "ok\|success\|created"; then
            echo -e "${GREEN}✓ CREATE passed${NC}"
            ((test_passed++))
        else
            echo -e "${RED}✗ CREATE failed${NC}"
            ((test_failed++))
        fi
        
        sleep 1
        
        # Test 2: VIEW
        echo "Test 2: VIEW files"
        result=$(echo "VIEW" | timeout 2 ../client 2>&1 <<EOF
smoke_user
EOF
)
        if echo "$result" | grep -qi "smoke_test\|-->"; then
            echo -e "${GREEN}✓ VIEW passed${NC}"
            ((test_passed++))
        else
            echo -e "${RED}✗ VIEW failed${NC}"
            ((test_failed++))
        fi
        
        # Test 3: LIST
        echo "Test 3: LIST users"
        result=$(echo "LIST" | timeout 2 ../client 2>&1 <<EOF
smoke_user
EOF
)
        if echo "$result" | grep -qi "user\|-->"; then
            echo -e "${GREEN}✓ LIST passed${NC}"
            ((test_passed++))
        else
            echo -e "${RED}✗ LIST failed${NC}"
            ((test_failed++))
        fi
        
        # Summary
        echo -e "\n${BLUE}Smoke Test Summary:${NC}"
        echo -e "Passed: ${GREEN}$test_passed${NC}"
        echo -e "Failed: ${RED}$test_failed${NC}"
        
        if [ $test_failed -eq 0 ]; then
            echo -e "\n${GREEN}✓ Basic functionality working!${NC}"
            exit_code=0
        else
            echo -e "\n${RED}✗ Some basic tests failed${NC}"
            exit_code=1
        fi
        ;;
    q|Q)
        echo "Exiting..."
        exit 0
        ;;
    *)
        echo -e "${RED}Invalid choice${NC}"
        exit 1
        ;;
esac

# Final report
echo -e "\n${BLUE}════════════════════════════════════════════════════════════${NC}"
if [ $exit_code -eq 0 ]; then
    echo -e "${GREEN}   ✓ ALL TESTS PASSED!${NC}"
else
    echo -e "${RED}   ✗ SOME TESTS FAILED${NC}"
    echo -e "${YELLOW}   Check the output above for details${NC}"
fi
echo -e "${BLUE}════════════════════════════════════════════════════════════${NC}\n"

exit $exit_code
