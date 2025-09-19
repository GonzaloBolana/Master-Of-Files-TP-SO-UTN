#include <../../utils/src/comunicacion.h>

#define BLOCK_SIZE 128 

t_log *logger_storage;
t_config* config_storage;

int main(int argc, char* argv[]) {
    //saludar("storage")

   t_log* logger_storage = iniciar_logger("Storage.log", "STORAGE-LOG Inicializado", 1, LOG_LEVEL_INFO);
   log_info(logger_storage,"STORAGE-LOG Inicializado");
    config_storage = iniciar_config("storage.config");

    char* puerto_escucha = config_get_string_value(config_storage, "PUERTO_ESCUCHA");
    int server_fd = iniciar_servidor(puerto_escucha, logger_storage);  //IP y puerto sacados de la seccion de arch de config en Storage-consignas
    if(server_fd != -1)
    {
        log_info(logger_storage,"Esperando a que se conecten clientes...");
        esperar_cliente(server_fd, logger_storage);
    }
    //Nota interna: consultar si esos valores son fijos o se pueden cambiar
    int cliente_fd = esperar_cliente(server_fd, logger_storage); //cuando se conecta alguien, tira el log informativo
    log_info(logger_storage, "## Worker conectado");
    //nota interna: como diferencia un worker de un master, por ej? habria que agregar algun protocolo para que rechace conexiones que no sean workers?

    // Aca le manda al worker el tamaño del bloque (en teoria)
    int block_tam= BLOCK_SIZE;
    send(cliente_fd, &block_tam, sizeof(int), 0);
    log_info(logger_storage, "## Tamaño del bloque enviado: %d", BLOCK_SIZE);

    //cerramos todo
    close(cliente_fd); //nota interna: siempre se cierra primero el cliente y despues el servidor, pa evitar problemas
    close(server_fd);
    log_destroy(logger_storage);
    return 0;
}
