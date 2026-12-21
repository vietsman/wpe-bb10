#include <cstdio>
#include <thread>
#include <string>
#include <unistd.h>

int main()
{
    std::string s = "bb10-hello";
    std::thread t([&] { s += "-thread"; });
    t.join();
    std::printf("%s pid=%d ptr=%zu\n", s.c_str(), (int)getpid(), sizeof(void*));
    return 0;
}
