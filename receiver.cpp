#include "local_smtp.hpp"
int main(int argc,char** argv){
    try{
        lab::Network net;
        lab::Server server;
        std::cout<<"Ожидание клиента на 127.0.0.1:2525 (5 минут)"<<std::endl;
        server.receive(argc==2 && std::string(argv[1])=="--reject",true);
    } catch(const std::exception& e){ std::cerr<<e.what()<<'\n'; return 1; }
}
