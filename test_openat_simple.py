#!/usr/bin/env python3

import re
import sys
import subprocess

class TestBase:
    class AssertFail(RuntimeError):
        pass

    def __init__(self, name, count):
        self.name = "test_" + name
        self.count = count
        self.result = []

    def assert_util(self, func, rep, msg, *args):
        self.result.append({
            "rep": rep,
            "res": func(*args),
            "arg": args,
            "msg": msg
        })
        result = self.result[-1]['res']
        print(f"断言 {len(self.result)}: {repr(args[0])} {rep} {repr(args[1]) if len(args) > 1 else ''} -> {result}")
        if not result:
            print(f"断言失败在第{len(self.result)}个")
            raise self.AssertFail()

    def assert_equal(self, v1, v2, msg=''):
        self.assert_util(lambda a, b: a == b, "=", msg, v1, v2)

    def assert_great(self, v1, v2, msg=''):
        self.assert_util(lambda a, b: a > b, ">", msg, v1, v2)
    
    def assert_ge(self, v1, v2, msg=''):
        self.assert_util(lambda a, b: a >= b, ">=", msg, v1, v2)

    def start(self, data):
        print(f"\n开始测试 {self.name}")
        self.result = []
        try:
            self.test(data)
            print(f"测试完成，所有断言通过")
        except Exception as e:
            print(f"测试异常: {e}")
            print(f"异常时已完成的断言数: {len(self.result)}")
    
    def get_result(self):
        return {
            "name": self.name,
            "all": self.count,
            "pass": len([x for x in self.result if x['res']]),
            "score": len([x for x in self.result if x['res']]),
        }

class test_openat(TestBase):
    def __init__(self):
        super().__init__("openat", 4)

    def test(self, data):
        print(f"测试数据类型: {type(data)}, 长度: {len(data)}")
        for i, line in enumerate(data):
            print(f"data[{i}] = {repr(line)}")
            
        self.assert_ge(len(data), 3)
        
        r = re.findall(r"open dir fd: (\d+)", data[0])
        print(f"第一行正则匹配: {r}")
        if r:
            self.assert_great(int(r[0]), 1)
            
        r1 = re.findall(r"openat fd: (\d+)", data[1])
        print(f"第二行正则匹配: {r1}")
        if r1:
            self.assert_great(int(r1[0]), int(r[0]))
            
        # 关键测试：尝试不同的处理方式
        third_line = data[2]
        expected = "openat success."
        
        print(f"原始第三行: {repr(third_line)}")
        print(f"期望值: {repr(expected)}")
        
        # 方法1：直接比较
        if third_line == expected:
            print("✅ 直接比较成功")
        else:
            print("❌ 直接比较失败")
        
        # 方法2：去除换行符后比较  
        third_line_stripped = third_line.rstrip('\n')
        print(f"去除换行符后: {repr(third_line_stripped)}")
        if third_line_stripped == expected:
            print("✅ 去除换行符后比较成功")
        else:
            print("❌ 去除换行符后比较也失败")
        
        # 方法3：去除所有空白字符后比较
        third_line_clean = third_line.strip()
        print(f"去除所有空白后: {repr(third_line_clean)}")
        if third_line_clean == expected:
            print("✅ 去除所有空白后比较成功")
        else:
            print("❌ 去除所有空白后比较也失败")
            
        # 执行原始的断言（预期会失败）
        self.assert_equal(data[2], "openat success.")

# 获取实际数据
result = subprocess.run([
    'bash', '-c', 
    'cd /code/xv6-riscv && TEST_NAME="basic" && START_MARKER_REGEX="#### OS COMP TEST GROUP START ${TEST_NAME}" && END_MARKER_REGEX="#### OS COMP TEST GROUP END ${TEST_NAME}" && awk "/${START_MARKER_REGEX}/{p=1;next} /${END_MARKER_REGEX}/{p=0} p" qemu.log'
], capture_output=True, text=True)

print("提取的原始数据:")
print(repr(result.stdout))

# 模拟stdin.readlines()的处理
lines = result.stdout.splitlines(keepends=True)

# 解析openat测试数据
test_data = []
in_openat = False

for line in lines:
    if "========== START test_openat ==========" in line:
        test_data = []
        in_openat = True
        continue
    elif "========== END test_openat ==========" in line:
        if in_openat and test_data:
            print(f"\n找到openat测试数据: {test_data}")
            
            # 测试
            test = test_openat()
            test.start(test_data)
            result = test.get_result()
            print(f"\n测试结果: {result}")
            break
        in_openat = False
        test_data = []
    elif in_openat:
        test_data.append(line)

print("\n测试完成！") 