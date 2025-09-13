#include <../../utils/src/comunicacion.h>

t_log* logger_master; //Chequear bien el tema de los extenr logger y config. Porque globalmente no me funciono con logger y config.
t_config* config_master;

#define MAX_WORKERS 32

int main()
{

typedef struct {
    int fd;
    int worker_id;
    bool ocupado;
} t_worker_entry;

t_worker_entry workers[MAX_WORKERS];
int workers_count = 0;
static int query_id_global = 0; // contador de queries
int next_query_id = 0;

// inicializar tabla workers
for (int i = 0; i < MAX_WORKERS; i++) { workers[i].fd = -1; workers[i].worker_id = -1; workers[i].ocupado = false; }
logger_master = iniciar_logger("Master.log", "MASTER-LOG", 1, LOG_LEVEL_INFO);
log_info(logger_master, "MASTER-LOG Inicializado");
config_master = iniciar_config("cliente-master.config");

    char* puerto_escucha = config_get_string_value(config_master, "PUERTO_ESCUCHA");
    //char* algoritmo_planificacion = config_get_string_value(config_master, "ALGORITMO_PLANIFICACION");
   //char* tiempo_aging = config_get_string_value(config_master, "TIEMPO_AGING");
   
    int server_master = iniciar_servidor(puerto_escucha, logger_master);
    if(server_master != -1)
    {
        log_info(logger_master,"Esperando a que se conecten clientes...");
        esperar_cliente(server_master, logger_master);
    }
    //BUCLE PRINCIPAL.
    while (1)
    {
        int cliente_fd = esperar_cliente(server_master, logger_master);
        if(cliente_fd == -1){
            log_error(logger_master, "ERROR al aceptar aceptar al cliente");
            continue;
        }
        int tipo = 0;
        if (recv(cliente_fd, &tipo, sizeof(int), MSG_WAITALL) <= 0) {
            log_error(logger_master, "No se pudo recibir 'tipo' desde el cliente");
            close(cliente_fd);
            continue;
        }
        if(tipo==1)
        { //significa que se conecto un worker
            int worker_id ;
            recv(cliente_fd, &worker_id, sizeof(int),MSG_WAITALL);
            log_info(logger_master, "Conectado al worker %d", worker_id);
        
            int pos = -1; //posicion

            for (int i=0;i<MAX_WORKERS;i++)
            {
                if (workers[i].fd == cliente_fd || workers[i].fd == -1) { pos = i; break; }
            }

            if (pos != -1) 
            {
                workers[pos].fd = cliente_fd;
                workers[pos].worker_id = worker_id;
                workers[pos].ocupado = false;
                workers_count++;
                log_info(logger_master, "## Se conecta el Worker %d - Cantidad total de Workers: %d", worker_id, workers_count);
            }

        } else if (tipo == 2) 
        { 
            char path_query[256];  //nota interna: temporal, hay que evaluar si a futuro conviene que sea mas grande 
            memset(path_query, 0, sizeof(path_query));
            int prioridad;

            recv(cliente_fd, path_query, sizeof(path_query), MSG_WAITALL);
            recv(cliente_fd, &prioridad, sizeof(int), MSG_WAITALL);

            int query_id = query_id_global++;
            
            log_info(logger_master,
                "## Se conectó un Query Control para ejecutar la Query %s con prioridad %d - Id asignado: %d.",
                path_query, prioridad, query_id);
        

            int idx_worker = -1;
            for (int i=0;i<MAX_WORKERS;i++){
                if (workers[i].fd != -1 && workers[i].ocupado == false) { idx_worker = i; break; }

            }  
            if (idx_worker == -1) {
                //THats meeans: NO hay worker dispo
                enviar_mensaje("NO_WORKER_AVAILABLE", cliente_fd);
                log_info(logger_master, "No hay workers libres para la Query %d", query_id);
            } else {
                //SI encuentra uno libre, lo marca ocupado y le pasa la info
                workers[idx_worker].ocupado = true;
                int fd_worker = workers[idx_worker].fd;
                int worker_id = workers[idx_worker].worker_id;

                enviar_mensaje(path_query, fd_worker);
                send(fd_worker, &prioridad, sizeof(int), 0);
                send(fd_worker, &query_id, sizeof(int), 0);

                log_info(logger_master, "## Se envía la Query %d al Worker %d", query_id, worker_id);

                enviar_mensaje("QUERY_ASSIGNED", cliente_fd);
            }
        }

    }//while
    terminar_programa(server_master, logger_master, config_master);
}//main


