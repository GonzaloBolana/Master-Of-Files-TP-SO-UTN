#include <../../utils/src/comunicacion.h>

int main(int argc, char* argv[]) {
    //saludar("worker");
  t_log* logger = log_create("worker.log", "WORKER", 1, LOG_LEVEL_INFO);

  // Primero se intenta conectar al storage
    int fd_storage = crear_conexion("127.0.0.1", "9002", logger);
    if(fd_storage == -1) {
        log_error(logger, "No se pudo conectar al Storage");
        return 1;
    }
    log_info(logger, "## Se pudo conectar al Storage");

    //recibir el tamaño del bloque 
 int block_size; //variable local para guardar el tam
     recv(fd_storage, &block_size, sizeof(int), MSG_WAITALL);
    log_info(logger, ">> BLOCK_SIZE recibido: %d", block_size);
    //nota interna: el handshaker donde va? 

    //NOs conectamos al amster

    int fd_master= crear_conexion("127.0.0.1", "9001", logger);
    if(fd_master == -1) {
        log_error(logger, "No se pudo conectar al Master, que lastima :C");
        return 1;
    }
    log_info(logger, ">> Master conectado!");

    //Para que el master pueda saber que quien se conecta es un worker, le envia un entero
    int tipo= 1;
    send(fd_master, &tipo, sizeof(int),0);


//LE envio el id al master
  int id_worker=1; //cada id es unico
     send(fd_master, &id_worker, sizeof(int),0);
log_info(logger,"ID enviado, esperando confirmación");

close(fd_storage);
    close(fd_master);
    log_destroy(logger);
    return 0;

}
