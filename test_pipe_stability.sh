#!/bin/bash

echo "=== Pipe 系统调用稳定性测试 ==="
echo "将运行多次评测来检测 pipe 测试的稳定性"
echo

count=0
success=0
fail=0

for i in {1..10}; do
    echo "========== 第 $i 次测试 =========="
    
    # 运行评测脚本并捕获输出
    output=$(./judge.sh 2>&1)
    
    # 提取pipe测试结果
    pipe_score=$(echo "$output" | grep "^pipe" | awk '{print $4}')
    
    if [ "$pipe_score" = "4" ]; then
        echo "✅ pipe 测试获得满分 (4/4)"
        ((success++))
    else
        echo "❌ pipe 测试失败，得分: $pipe_score/4"
        echo "失败输出:"
        echo "$output" | grep -A10 -B10 "pipe"
        echo
        ((fail++))
        
        # 如果失败，询问是否继续
        echo "检测到失败情况！是否继续测试？(y/n)"
        read -r response
        if [[ ! "$response" =~ ^[Yy]$ ]]; then
            break
        fi
    fi
    
    ((count++))
    echo "当前统计: $success 成功, $fail 失败"
    echo
    
    # 短暂延迟
    sleep 1
done

echo "========== 测试结果汇总 =========="
echo "总测试次数: $count"
echo "成功次数: $success"
echo "失败次数: $fail"
echo "成功率: $(( success * 100 / count ))%"

if [ $fail -gt 0 ]; then
    echo "⚠️  检测到 pipe 测试存在不稳定性！"
else
    echo "✅ pipe 测试表现稳定！"
fi 