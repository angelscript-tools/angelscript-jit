// SPDX-License-Identifier: BSD-2-Clause

bool isEvenDirect(int value)
{
    if (value == 0) return true;
    return isOddDirect(value - 1);
}

bool isOddDirect(int value)
{
    if (value == 0) return false;
    return isEvenDirect(value - 1);
}

int chainLeaf(int value)
{
    return value * value + 3;
}

int chainMiddle(int value)
{
    int saved = value + 5;
    int result = chainLeaf(value);
    return saved + result;
}

int chainTop(int value)
{
    int saved = value + 7;
    int result = chainMiddle(value);
    return saved + result;
}

int withDirectObjects(int value)
{
    string label = "jit";
    array<int> values(2);
    values[0] = value;
    values[1] = int(label.length());
    return values[0] + values[1];
}

int directDivide(int value)
{
    return 60 / (value - 7);
}

int coldTarget(int value)
{
    return value + 6;
}

int coldCaller(int value)
{
    if (value == 0) return 3;
    return coldTarget(value) + 1;
}

int boundedDirect(int depth)
{
    if (depth == 64) return -1;
    int saved = depth + 25;
    try { return boundedDirect(depth + 1); }
    catch { return saved; }
}

void testMutualRecursion()
{
    print(isEvenDirect(18) ? "even" : "odd");
    print(isOddDirect(18) ? "odd" : "even");
}

void testDeepMutualRecursion()
{
    print(isEvenDirect(2049) ? "even" : "odd");
}

void testThreeFunctionChain()
{
    print(int64(chainTop(4)));
}

void testDirectObjects()
{
    print(int64(withDirectObjects(9)));
}

void testDirectException()
{
    int saved = 12;
    try { print(int64(directDivide(7))); }
    catch { print("caught"); print(int64(saved)); }
    print(int64(directDivide(10)));
}

void testDirectStackLimit()
{
    print(int64(boundedDirect(0)));
}
