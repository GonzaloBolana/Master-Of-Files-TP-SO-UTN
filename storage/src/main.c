#include <../../utils/src/comunicacion.h>

#define BLOCK_SIZE 3 // num random pero fijo

int main(int argc, char* argv[]) {
    //saludar("storage")

   t_log* logger = log_create("storage.log", "STORAGE", 1, LOG_LEVEL_INFO);
    int server_fd = iniciar_servidor("127.0.0.1", "9002");  //IP y puerto sacados de la seccion de arch de config en Storage-consignas
    //Nota interna: consultar si esos valores son fijos o se pueden cambiar

    log_info(logger, "## Storage listo para conexiones en el puerto 9002");

    int cliente_fd = esperar_cliente(server_fd, logger); //cuando se conecta alguien, tira el log informativo
    log_info(logger, "## Worker conectado");
    saludar("Bienvenido, worker!");
//nota interna: como diferencia un worker de un master, por ej? habria que agregar algun protocolo para que rechace conexiones que no sean workers?

    // Aca le manda al worker el tamaño del bloque (en teoria)
    int block_tam= BLOCK_SIZE;
    send(cliente_fd, &block_tam, sizeof(int), 0);
    log_info(logger, "## BLOCK_SIZE enviado: %d", BLOCK_SIZE);

//cerramos todo
    close(cliente_fd); //nota interna: siempre se cierra primero el cliente y despues el servidor, pa evitar problemas
    close(server_fd);
    log_destroy(logger);
    return 0;
}
